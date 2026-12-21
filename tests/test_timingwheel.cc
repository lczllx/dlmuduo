#include <gtest/gtest.h>
#include "EventLoop.hpp"

// TimerCancel 会从 _timers/_entries 删除定时器，cancel 后 HasTimer 返回 false。

TEST(TimingWheel, AddAndHasTimer) {
    EventLoop loop;
    EXPECT_FALSE(loop.HasTimer(1));
    loop.TimerAdd(1, 10, []() {});
    EXPECT_TRUE(loop.HasTimer(1));
}

TEST(TimingWheel, CancelRemovesTimer) {
    EventLoop loop;
    loop.TimerAdd(1, 10, []() { FAIL() << "cancelled timer fired"; });
    EXPECT_TRUE(loop.HasTimer(1));
    loop.TimerCancel(1);
    EXPECT_FALSE(loop.HasTimer(1));
}

TEST(TimingWheel, RefreshExtendsTimer) {
    EventLoop loop;
    loop.TimerAdd(1, 20, []() {});
    loop.TimerReflesh(1);
    EXPECT_TRUE(loop.HasTimer(1));
}

TEST(TimingWheel, CancelNonexistent) {
    EventLoop loop;
    loop.TimerCancel(999);
    loop.TimerReflesh(999);
    SUCCEED();
}

TEST(TimingWheel, MultipleTimers) {
    EventLoop loop;
    for (int i = 1; i <= 5; i++)
        loop.TimerAdd(i, i * 10, []() {});
    for (int i = 1; i <= 5; i++)
        EXPECT_TRUE(loop.HasTimer(i));
}
