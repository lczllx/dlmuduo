#ifndef MUDUO_TEST_EPOLL_CTL_SPY_HPP
#define MUDUO_TEST_EPOLL_CTL_SPY_HPP

#include <atomic>
#include <sys/epoll.h>
#include <sys/syscall.h>
#include <unistd.h>

// 测试用 epoll_ctl 计数桩：每个测试二进制最多包含一次本头文件。
namespace test_spy {
inline std::atomic<long>& epollCtlCalls() {
    static std::atomic<long> calls{0};
    return calls;
}
inline std::atomic<void*>& lastEpollCtlDataPtr() {
    static std::atomic<void*> ptr{nullptr};
    return ptr;
}
inline void ResetEpollCtlCalls() {
    epollCtlCalls().store(0, std::memory_order_relaxed);
    lastEpollCtlDataPtr().store(nullptr, std::memory_order_relaxed);
}
inline long EpollCtlCallCount() {
    return epollCtlCalls().load(std::memory_order_relaxed);
}
inline void* LastEpollCtlDataPtr() {
    return lastEpollCtlDataPtr().load(std::memory_order_relaxed);
}
}  // namespace test_spy

extern "C" int epoll_ctl(int epfd, int op, int fd, struct epoll_event* event) noexcept {
    test_spy::epollCtlCalls().fetch_add(1, std::memory_order_relaxed);
    test_spy::lastEpollCtlDataPtr().store(event ? event->data.ptr : nullptr, std::memory_order_relaxed);
    return static_cast<int>(::syscall(SYS_epoll_ctl, epfd, op, fd, event));
}

#endif
