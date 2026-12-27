#include <gtest/gtest.h>
#include "Connection.hpp"
#include "EventLoop.hpp"
#include "Socket.hpp"
#include "epoll_ctl_spy.hpp"
#include <string>
#include <thread>
#include <utility>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static std::pair<int, int> MakePair() {
    int sv[2];
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    return {sv[0], sv[1]};
}

TEST(Connection, ConstructAndDestroy) {
    auto [srv, cli] = MakePair();
    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    EXPECT_EQ(conn->Fd(), cli);
    EXPECT_EQ(conn->Id(), 1);
    EXPECT_FALSE(conn->Connected());
    close(srv);
}

TEST(Connection, SetCallbacks) {
    auto [srv, cli] = MakePair();
    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    conn->SetConnectedCallBack([](const PtrConnection&) {});
    conn->SetClosedCallBack([](const PtrConnection&) {});
    conn->SetMessageCallBack([](const PtrConnection&, Buffer*) {});
    conn->SetAnyEventCallBack([](const PtrConnection&) {});
    close(srv);
    SUCCEED();
}

TEST(Connection, Context) {
    auto [srv, cli] = MakePair();
    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    conn->SetContext(Any(42));
    EXPECT_TRUE(conn->GetContext()->has_value());
    EXPECT_EQ(*conn->GetContext()->get<int>(), 42);
    close(srv);
}

TEST(Connection, EnableInactiveRelease) {
    auto [srv, cli] = MakePair();
    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    conn->EnableInactiveRelease(60);
    conn->CancelInactiveRelease();
    close(srv);
}

TEST(Connection, SendDirectWritesWithoutEpollCtl) {
    auto [srv, cli] = MakePair();
    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    conn->Established();
    test_spy::ResetEpollCtlCalls();

    const std::string first = "hello_";
    const std::string second = "keepalive";
    conn->Send(first.data(), first.size());
    conn->Send(second.data(), second.size());
    conn->Send("", 0); // 空发送不应触发任何写事件更新
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 0);

    char buf[64] = {};
    ssize_t n = ::recv(srv, buf, sizeof(buf), MSG_DONTWAIT);
    ASSERT_EQ(n, static_cast<ssize_t>(first.size() + second.size()));
    EXPECT_EQ(std::string(buf, static_cast<size_t>(n)), first + second);
    ::close(srv);
}

TEST(Connection, SendCrossThreadDirectWriteInLoop) {
    auto [srv, cli] = MakePair();
    struct timeval tv{2, 0};
    ASSERT_EQ(::setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)), 0);

    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    conn->Established();
    test_spy::ResetEpollCtlCalls();

    const std::string payload = "from_other_thread";
    std::string received;
    std::thread sender([conn, &payload]() {
        conn->Send(payload.data(), payload.size());
    });
    std::thread reader([&]() {
        char buf[64] = {};
        ssize_t n = ::recv(srv, buf, sizeof(buf), 0);
        if (n > 0)
            received.assign(buf, static_cast<size_t>(n));
        loop.Quit();
    });
    loop.Start();
    sender.join();
    reader.join();

    EXPECT_EQ(received, payload);
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 0);
    ::close(srv);
}

TEST(Connection, QueuedSendOwnsDataAndPreservesOrder) {
    auto [srv, cli] = MakePair();
    struct timeval tv{2, 0};
    ASSERT_EQ(::setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)), 0);
    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    conn->Established();

    // 等发送线程退出后再启动 loop，确保任务不依赖调用方的内存。
    const std::string expected = std::string("a\0b", 3) + std::string(2048, 'x');
    std::thread sender([conn]() {
        std::string first("a\0b", 3);
        conn->Send(first.data(), first.size());
        first.assign(3, 'z');
        conn->Send(std::string());
        std::string second(2048, 'x');
        conn->Send(std::move(second));
    });
    sender.join();

    std::string received(expected.size(), '\0');
    std::thread reader([&]() {
        ssize_t n = ::recv(srv, received.data(), received.size(), MSG_WAITALL);
        EXPECT_EQ(n, static_cast<ssize_t>(expected.size()));
        loop.Quit();
    });
    loop.Start();
    reader.join();
    EXPECT_EQ(received, expected);
    ::close(srv);
}

TEST(Connection, SendPartialQueuesAndDrainsWithoutLoss) {
    auto [srv, cli] = MakePair();
    int sndbuf = 4096;
    ASSERT_EQ(::setsockopt(cli, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf)), 0);
    struct timeval tv{5, 0};
    ASSERT_EQ(::setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)), 0);

    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    conn->Established();
    test_spy::ResetEpollCtlCalls();

    std::string payload(300000, '\0');
    for (size_t i = 0; i < payload.size(); ++i)
        payload[i] = static_cast<char>('a' + (i % 26));

    conn->Send(payload.data(), payload.size());
    // 直写命中但未写完：只注册一次 EPOLLOUT
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 1);

    std::string received;
    received.reserve(payload.size());
    std::thread reader([&]() {
        char buf[8192];
        while (received.size() < payload.size()) {
            ssize_t n = ::recv(srv, buf, sizeof(buf), 0);
            if (n <= 0)
                break;
            received.append(buf, static_cast<size_t>(n));
        }
        loop.Quit();
    });
    loop.Start();
    reader.join();

    EXPECT_EQ(received, payload);
    // 排空后关闭写监控：EnableWrite + DisableWrite 各一次
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 2);
    ::close(srv);
}

TEST(Connection, ShutdownAfterPartialSendFlushesRemainder) {
    auto [srv, cli] = MakePair();
    int sndbuf = 4096;
    ASSERT_EQ(::setsockopt(cli, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf)), 0);
    struct timeval tv{5, 0};
    ASSERT_EQ(::setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)), 0);

    EventLoop loop;
    PtrConnection conn(new Connection(&loop, 1, cli));
    bool closed = false;
    conn->SetClosedCallBack([&](const PtrConnection&) { closed = true; });
    conn->Established();
    test_spy::ResetEpollCtlCalls();

    std::string payload(300000, '\0');
    for (size_t i = 0; i < payload.size(); ++i)
        payload[i] = static_cast<char>('A' + (i % 26));

    conn->Send(payload.data(), payload.size());
    conn->Shutdown();
    // EnableWrite + DisableRead
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 2);

    std::string received;
    received.reserve(payload.size());
    std::thread reader([&]() {
        char buf[8192];
        while (received.size() < payload.size()) {
            ssize_t n = ::recv(srv, buf, sizeof(buf), 0);
            if (n <= 0)
                break;
            received.append(buf, static_cast<size_t>(n));
        }
        char extra;
        while (::recv(srv, &extra, 1, 0) > 0) {}
        loop.Quit();
    });
    loop.Start();
    reader.join();

    EXPECT_EQ(received, payload);
    EXPECT_TRUE(closed);
    // EnableWrite + DisableRead + DisableWrite + Remove(DEL)
    EXPECT_EQ(test_spy::EpollCtlCallCount(), 4);
    ::close(srv);
}
