#include <gtest/gtest.h>
#include "Channel.hpp"
#include "EventLoop.hpp"
#include "epoll_ctl_spy.hpp"
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <thread>
#include <atomic>
#include <unistd.h>
#include <memory>
#include <string>
#include <vector>

TEST(Channel, EnableDisableRead) {
    // 在一个独立线程中运行 EventLoop
    std::atomic<bool> ready{false};
    std::thread t([&]() {
        EventLoop loop;
        int efd = eventfd(0, EFD_NONBLOCK);
        Channel ch(&loop, efd);

        EXPECT_EQ(ch.Fd(), efd);
        EXPECT_FALSE(ch.ReadAble());
        EXPECT_FALSE(ch.WriteAble());

        ch.EnableRead();
        EXPECT_TRUE(ch.ReadAble());

        ch.DisableRead();
        EXPECT_FALSE(ch.ReadAble());

        ch.Remove();
        close(efd);
        ready = true;
    });
    t.join();
    EXPECT_TRUE(ready);
}

TEST(Channel, SetCallbacks) {
    EventLoop loop;
    int efd = eventfd(0, EFD_NONBLOCK);
    Channel ch(&loop, efd);

    int read_called = 0;
    ch.SetReadCallback([&]() { read_called++; });
    ch.SetWriteCallback([&]() {});
    ch.SetErrorCallback([&]() {});
    ch.SetCloseCallback([&]() {});
    ch.SetEventCallback([&]() {});

    ch.EnableRead();
    ch.DisableAll();
    close(efd);

    // 回调在事件触发时调用，这里仅验证设置不崩溃
    SUCCEED();
}

TEST(Channel, UpdateAndRemove) {
    EventLoop loop;
    int efd = eventfd(0, EFD_NONBLOCK);
    Channel ch(&loop, efd);

    ch.EnableRead();
    ch.EnableWrite();
    ch.DisableAll();
    ch.Remove();
    close(efd);
    SUCCEED();
}

TEST(Channel, DuplicateWriteToggleSkipsEpollCtl) {
    EventLoop loop;
    int sv[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    Channel ch(&loop, sv[0]);
    ch.EnableRead();

    test_spy::ResetEpollCtlCalls();
    ch.EnableWrite();
    EXPECT_TRUE(ch.WriteAble());
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 1);

    ch.EnableWrite();
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 1);

    ch.DisableWrite();
    EXPECT_FALSE(ch.WriteAble());
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 2);

    ch.DisableWrite();
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 2);

    ch.Remove();
    ::close(sv[0]);
    ::close(sv[1]);
}

TEST(Channel, PollerRegistersChannelPointer) {
    EventLoop loop;
    int sv[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    Channel ch(&loop, sv[0]);

    test_spy::ResetEpollCtlCalls();
    ch.EnableRead();
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 1);
    EXPECT_EQ(test_spy::LastEpollCtlDataPtr(), static_cast<void*>(&ch));

    ch.Remove();
    ::close(sv[0]);
    ::close(sv[1]);
}

namespace {
struct CopyProbe {
    int* copies;
    explicit CopyProbe(int* c) : copies(c) {}
    CopyProbe(const CopyProbe& other) : copies(other.copies) { ++*copies; }
    CopyProbe(CopyProbe&& other) noexcept : copies(other.copies) {}
    void operator()() const {}
};
}  // namespace

TEST(Channel, HandleEventOnlyCopiesNeededCallbacks) {
    EventLoop loop;
    int sv[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    Channel ch(&loop, sv[0]);
    int read_copies = 0, write_copies = 0, error_copies = 0, close_copies = 0;
    ch.SetReadCallback(CopyProbe(&read_copies));
    ch.SetWriteCallback(CopyProbe(&write_copies));
    ch.SetErrorCallback(CopyProbe(&error_copies));
    ch.SetCloseCallback(CopyProbe(&close_copies));

    read_copies = write_copies = error_copies = close_copies = 0;
    ch.SetREvent(EPOLLIN);
    ch.HandleEvent();

    EXPECT_GT(read_copies, 0);
    EXPECT_EQ(write_copies, 0);
    EXPECT_EQ(error_copies, 0);
    EXPECT_EQ(close_copies, 0);

    ::close(sv[0]);
    ::close(sv[1]);
}

TEST(Channel, HandleEventSurvivesDestructionInCallback) {
    EventLoop loop;
    int sv[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    auto holder = std::make_unique<Channel>(&loop, sv[0]);
    Channel* ch = holder.get();
    std::vector<std::string> order;
    ch->SetReadCallback([&]() {
        order.push_back("read");
        ch->Remove();
        holder.reset();
    });
    ch->SetWriteCallback([&]() { order.push_back("write"); });
    ch->SetEventCallback([&]() { order.push_back("event"); });
    ch->EnableRead();
    ch->EnableWrite();

    ch->SetREvent(EPOLLIN | EPOLLOUT);
    ch->HandleEvent();

    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], "read");
    EXPECT_EQ(order[1], "write");
    EXPECT_EQ(order[2], "event");
    ::close(sv[0]);
    ::close(sv[1]);
}
