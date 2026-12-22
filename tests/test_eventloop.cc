#include <gtest/gtest.h>
#include "EventLoop.hpp"
#include <functional>
#include <future>
#include <thread>
#include <utility>
#include <sys/eventfd.h>
#include <unistd.h>
#include <vector>

namespace {
struct MoveProbe {
    EventLoop* loop;
    bool* called;
    static int copies;
    static int moves;

    MoveProbe(EventLoop* l, bool* c) : loop(l), called(c) {}
    MoveProbe(const MoveProbe& other) : loop(other.loop), called(other.called) { ++copies; }
    MoveProbe(MoveProbe&& other) noexcept : loop(other.loop), called(other.called) { ++moves; }
    void operator()() const {
        *called = true;
        loop->Quit();
    }
};
int MoveProbe::copies = 0;
int MoveProbe::moves = 0;
}  // namespace

TEST(EventLoop, IsInLoop) {
    EventLoop loop;
    EXPECT_TRUE(loop.IsInLoop());
}

TEST(EventLoop, AssertInLoopDoesNotCrash) {
    EventLoop loop;
    loop.AssertInLoop();
}

TEST(EventLoop, RunInLoopFromSameThread) {
    EventLoop loop;
    bool called = false;
    loop.RunInLoop([&]() { called = true; });
    EXPECT_TRUE(called);
}

TEST(EventLoop, TimerAddAndCancel) {
    EventLoop loop;
    loop.TimerAdd(1, 10, []() {});
    EXPECT_TRUE(loop.HasTimer(1));
    loop.TimerCancel(1);
    EXPECT_FALSE(loop.HasTimer(1));  // cancel 会从 _timers 移除条目
}

TEST(EventLoop, TimerRefresh) {
    EventLoop loop;
    loop.TimerAdd(42, 30, []() {});
    EXPECT_TRUE(loop.HasTimer(42));
    loop.TimerReflesh(42);
    EXPECT_TRUE(loop.HasTimer(42));
    loop.TimerCancel(42);
}

TEST(EventLoop, HasTimerFalseForNonexistent) {
    EventLoop loop;
    EXPECT_FALSE(loop.HasTimer(999));
}

TEST(EventLoop, MultipleTimers) {
    EventLoop loop;
    loop.TimerAdd(1, 100, []() {});
    loop.TimerAdd(2, 200, []() {});
    loop.TimerAdd(3, 300, []() {});
    EXPECT_TRUE(loop.HasTimer(1));
    EXPECT_TRUE(loop.HasTimer(2));
    EXPECT_TRUE(loop.HasTimer(3));
    loop.TimerCancel(2);
    loop.TimerCancel(1);
    loop.TimerCancel(3);
}

TEST(EventLoop, TasksInLoopRvalueMovesTask) {
    EventLoop loop;
    bool called = false;
    MoveProbe::copies = 0;
    MoveProbe::moves = 0;
    std::function<void()> task = MoveProbe(&loop, &called);
    MoveProbe::copies = 0;
    MoveProbe::moves = 0;

    loop.TasksInLoop(std::move(task));
    EXPECT_EQ(MoveProbe::copies, 0);

    loop.Start();
    EXPECT_TRUE(called);
    EXPECT_EQ(MoveProbe::copies, 0);
}

TEST(EventLoop, RunInLoopRvalueFromOtherThread) {
    EventLoop loop;
    bool called = false;
    std::function<void()> task = MoveProbe(&loop, &called);
    MoveProbe::copies = 0;
    MoveProbe::moves = 0;

    std::thread producer([&]() {
        loop.RunInLoop(std::move(task));
    });
    producer.join();

    EXPECT_EQ(MoveProbe::copies, 0);
    loop.Start();
    EXPECT_TRUE(called);
    EXPECT_EQ(MoveProbe::copies, 0);
}

TEST(EventLoop, TasksInLoopLvalueCopiesTask) {
    EventLoop loop;
    bool called = false;
    std::function<void()> task = MoveProbe(&loop, &called);
    MoveProbe::copies = 0;
    MoveProbe::moves = 0;

    loop.TasksInLoop(task);
    EXPECT_GT(MoveProbe::copies, 0);
    loop.Start();
    EXPECT_TRUE(called);
}

TEST(EventLoop, StartOnOtherThreadUpdatesLoopThread) {
    EventLoop loop;
    EXPECT_TRUE(loop.IsInLoop());

    std::promise<bool> in_loop;
    std::future<bool> result = in_loop.get_future();
    std::thread runner([&]() { loop.Start(); });
    loop.TasksInLoop([&]() {
        in_loop.set_value(loop.IsInLoop());
        loop.Quit();
    });
    runner.join();
    EXPECT_TRUE(result.get());
}

TEST(EventLoop, ActiveBufferClearedBetweenIterations) {
    EventLoop loop;
    int efd = eventfd(0, EFD_NONBLOCK);
    ASSERT_GE(efd, 0);
    Channel ch(&loop, efd);
    int callback_calls = 0;
    int read_calls = 0;
    ch.SetReadCallback([&]() {
        ++callback_calls;
        uint64_t v = 0;
        if (::read(efd, &v, sizeof(v)) < 0)
            return;
        ++read_calls;
        if (read_calls == 1) {
            loop.TasksInLoop([&]() {
                uint64_t one = 1;
                ssize_t n = ::write(efd, &one, sizeof(one));
                (void)n;
            });
        } else if (read_calls == 2) {
            loop.Quit();
        }
    });
    ch.EnableRead();

    uint64_t one = 1;
    ASSERT_EQ(::write(efd, &one, sizeof(one)), static_cast<ssize_t>(sizeof(one)));
    loop.Start();

    ch.Remove();
    ::close(efd);
    EXPECT_EQ(read_calls, 2);
    EXPECT_EQ(callback_calls, 2);
}

TEST(EventLoop, TasksInLoopFromEventHandlerAndPendingTask) {
    EventLoop loop;
    int efd = eventfd(0, EFD_NONBLOCK);
    ASSERT_GE(efd, 0);
    Channel ch(&loop, efd);
    std::vector<int> order;
    ch.SetReadCallback([&]() {
        uint64_t v = 0;
        if (::read(efd, &v, sizeof(v)) < 0)
            return;
        order.push_back(1);
        loop.TasksInLoop([&]() {
            order.push_back(2);
            // 在待执行任务内继续入队：本轮 RunAllTask 不会再处理新任务，
            // 必须通过 eventfd 唤醒下一轮循环
            loop.TasksInLoop([&]() {
                order.push_back(3);
                loop.Quit();
            });
        });
        order.push_back(4);
    });
    ch.EnableRead();

    uint64_t one = 1;
    ASSERT_EQ(::write(efd, &one, sizeof(one)), static_cast<ssize_t>(sizeof(one)));
    loop.Start();

    ch.Remove();
    ::close(efd);
    ASSERT_EQ(order.size(), 4u);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 4);
    EXPECT_EQ(order[2], 2);
    EXPECT_EQ(order[3], 3);
}
