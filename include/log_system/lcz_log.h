/* 全局接口：可选包含。muduo 工程请优先使用上层 include/Logger.hpp，避免重复定义 L_* 宏。 */
#pragma once
#include "utility.hpp"
#include "level.hpp"
#include "message.hpp"
#include "Logformat.hpp"
#include "sink.hpp"
#include "Logger.hpp"
#include "buffer.hpp"
#include "looper.hpp"

namespace dlmuduo {

inline Logger::ptr getLogger(const std::string&name = "root_logger") {
    Logger::ptr logger = LoggerManager::getInstance().getLogger(name.c_str());
    if (logger == nullptr) {
        logger = LoggerManager::getInstance().rootLogger();
    }
    return logger;
}

// 返回引用：日志宏每调用一次都取一次根日志器，按值返回会拷贝 shared_ptr
// （原子 RMW），是热路径开销，并会在多线程间制造伪 happens-before。
inline const Logger::ptr &getrootLogger() {
    return LoggerManager::getInstance().rootLogger();
}

}  // namespace dlmuduo

// 级别检查放在宏里：被关闭的级别不在调用点构造 fmt 的 std::string。
// Logger 的 fmt 形参是 const std::string&，字面量在参数传递时就会分配，
// 函数体内的级别检查只能跳过格式化，跳不过这次堆分配。
#define DLMUDUO_DEBUG(fmt, ...)                                                     \
    do {                                                                        \
        if (dlmuduo::getrootLogger()->shouldLog(dlmuduo::LogLevel::value::DEBUG))       \
            dlmuduo::getrootLogger()->Debug(__FILE__, static_cast<size_t>(__LINE__), \
                                        fmt, ##__VA_ARGS__);                    \
    } while (0)
#define DLMUDUO_INFO(fmt, ...)                                                      \
    do {                                                                        \
        if (dlmuduo::getrootLogger()->shouldLog(dlmuduo::LogLevel::value::INFO))        \
            dlmuduo::getrootLogger()->Info(__FILE__, static_cast<size_t>(__LINE__),  \
                                       fmt, ##__VA_ARGS__);                     \
    } while (0)
#define DLMUDUO_WARN(fmt, ...)                                                      \
    do {                                                                        \
        if (dlmuduo::getrootLogger()->shouldLog(dlmuduo::LogLevel::value::WARN))        \
            dlmuduo::getrootLogger()->Warn(__FILE__, static_cast<size_t>(__LINE__),  \
                                       fmt, ##__VA_ARGS__);                     \
    } while (0)
#define DLMUDUO_ERROR(fmt, ...)                                                     \
    do {                                                                        \
        if (dlmuduo::getrootLogger()->shouldLog(dlmuduo::LogLevel::value::ERROR))       \
            dlmuduo::getrootLogger()->Error(__FILE__, static_cast<size_t>(__LINE__), \
                                        fmt, ##__VA_ARGS__);                    \
    } while (0)
#define DLMUDUO_FATAL(fmt, ...)                                                     \
    do {                                                                        \
        if (dlmuduo::getrootLogger()->shouldLog(dlmuduo::LogLevel::value::FATAL))       \
            dlmuduo::getrootLogger()->Fatal(__FILE__, static_cast<size_t>(__LINE__), \
                                        fmt, ##__VA_ARGS__);                    \
    } while (0)
