// =============================================================================
// test_log_macro.cc — LCZ_* 日志宏的调用点级别检查
// -----------------------------------------------------------------------------
// 总测什么：
//   lcz_log.h 的宏在调用 Logger 之前用 shouldLog 判断级别；被关闭的级别不在
//   调用点构造 fmt 的 std::string，也不对实参求值。
// 不测什么：
//   格式化输出内容、sink、异步落盘（这些属于 logger 本身）。
//
// 分块说明：
//   §1 OFF 下五个级别的宏都不求值实参。
//   §2 DEBUG 打开后 DEBUG 宏照常求值，提前检查没有把开启的路径短路掉。
//   §3 shouldLog 与 Logger 内部过滤边界一致，含 OFF。
// =============================================================================

#include <gtest/gtest.h>

#include <atomic>
#include <cstdlib>
#include <new>
#include <type_traits>

#include "log_system/lcz_log.h"

static_assert(std::is_same<decltype(lcz::getrootLogger()),
                            lcz::Logger::ptr>::value,
              "getrootLogger() must return a Logger::ptr snapshot by value");

namespace {

bool g_count_allocations = false;
std::atomic<size_t> g_allocation_count{0};

// 测试会改根日志器级别，结束后恢复原值。不能用写死的级别：默认是 INFO，
// 把它留成 DEBUG 会让后续用例把所有 debug 日志打到 stdout。
class RootLevelGuard {
public:
    explicit RootLevelGuard(lcz::LogLevel::value level)
        : _saved(lcz::getrootLogger()->getLevel())
    {
        lcz::getrootLogger()->setLevel(level);
    }
    ~RootLevelGuard()
    {
        lcz::getrootLogger()->setLevel(_saved);
    }

private:
    lcz::LogLevel::value _saved;
};

}  // namespace

// -----------------------------------------------------------------------------
// §1 关闭级别不求值实参
// -----------------------------------------------------------------------------

TEST(LogMacro, OffLevelDoesNotEvaluateArguments)
{
    RootLevelGuard guard(lcz::LogLevel::value::OFF);
    int evaluated = 0;

    LCZ_DEBUG("evaluated=%d", ++evaluated);
    LCZ_INFO("evaluated=%d", ++evaluated);
    LCZ_WARN("evaluated=%d", ++evaluated);
    LCZ_ERROR("evaluated=%d", ++evaluated);
    LCZ_FATAL("evaluated=%d", ++evaluated);

    EXPECT_EQ(0, evaluated);
}

// -----------------------------------------------------------------------------
// §2 开启级别继续求值
// -----------------------------------------------------------------------------

TEST(LogMacro, EnabledDebugEvaluatesArguments)
{
    RootLevelGuard guard(lcz::LogLevel::value::DEBUG);
    int evaluated = 0;

    LCZ_DEBUG("log macro probe evaluated=%d", ++evaluated);

    EXPECT_EQ(1, evaluated);
}

// -----------------------------------------------------------------------------
// §3 shouldLog 与内部过滤边界
// -----------------------------------------------------------------------------

TEST(LogMacro, ShouldLogMatchesFilterBoundary)
{
    RootLevelGuard guard(lcz::LogLevel::value::ERROR);
    auto *logger = lcz::getrootLogger().get();

    EXPECT_FALSE(logger->shouldLog(lcz::LogLevel::value::DEBUG));
    EXPECT_FALSE(logger->shouldLog(lcz::LogLevel::value::INFO));
    EXPECT_FALSE(logger->shouldLog(lcz::LogLevel::value::WARN));
    EXPECT_TRUE(logger->shouldLog(lcz::LogLevel::value::ERROR));
    EXPECT_TRUE(logger->shouldLog(lcz::LogLevel::value::FATAL));

    // OFF 允许的等级集合为空：任何级别都不应通过。
    logger->setLevel(lcz::LogLevel::value::OFF);
    EXPECT_FALSE(logger->shouldLog(lcz::LogLevel::value::DEBUG));
    EXPECT_FALSE(logger->shouldLog(lcz::LogLevel::value::FATAL));
}

// -----------------------------------------------------------------------------
// §4 关闭级别零分配
// -----------------------------------------------------------------------------

// noinline 避免 GCC 把 malloc/free 配对内联进头文件里的 new/delete 调用点，
// 触发 -Wmismatched-new-delete 误报。
__attribute__((noinline)) void *operator new(std::size_t size)
{
    if (g_count_allocations)
        g_allocation_count.fetch_add(1, std::memory_order_relaxed);
    void *p = std::malloc(size ? size : 1);
    if (!p)
        throw std::bad_alloc();
    return p;
}

__attribute__((noinline)) void *operator new[](std::size_t size)
{
    return ::operator new(size);
}

__attribute__((noinline)) void operator delete(void *p) noexcept
{
    std::free(p);
}

__attribute__((noinline)) void operator delete[](void *p) noexcept
{
    std::free(p);
}

__attribute__((noinline)) void operator delete(void *p, std::size_t) noexcept
{
    std::free(p);
}

__attribute__((noinline)) void operator delete[](void *p, std::size_t) noexcept
{
    std::free(p);
}

TEST(LogMacro, OffLevelDoesNotAllocate)
{
    RootLevelGuard guard(lcz::LogLevel::value::OFF);
    // 预热：确保单例与根日志器已完成惰性构造
    (void)lcz::getrootLogger();
    int evaluated = 0;
    g_allocation_count.store(0);
    g_count_allocations = true;
    for (int i = 0; i < 100; ++i)
    {
        LCZ_DEBUG("evaluated=%d", ++evaluated);
        LCZ_INFO("evaluated=%d", ++evaluated);
        LCZ_WARN("evaluated=%d", ++evaluated);
        LCZ_ERROR("evaluated=%d", ++evaluated);
        LCZ_FATAL("evaluated=%d", ++evaluated);
    }
    g_count_allocations = false;

    EXPECT_EQ(0, evaluated);
    EXPECT_EQ(0u, g_allocation_count.load());
}
