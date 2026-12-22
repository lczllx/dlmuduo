#include "../include/EventLoop.hpp"
#include "../include/Channel.hpp"
#include "log_system/lcz_log.h"
#include <cstring>
#include <cerrno>


EventLoop::EventLoop() :
    _thread_id(std::this_thread::get_id()),
    _quit(false),
    _running(false),
    _calling_task(false),
    _eventfd(CreateEventfd()),
    _event_channel(new Channel(this, _eventfd)),
    _timerqueue(this) {
    _event_channel->SetReadCallback(std::bind(&EventLoop::ReadEventfd, this));
    _event_channel->EnableRead();
    DLMUDUO_DEBUG("EventLoop constructed this=%p efd=%d", (void*)this, _eventfd);
}

EventLoop::~EventLoop() {
    Quit();
    // _eventfd 不在析构函数体中提前 close，否则 _event_channel 析构时
    // epoll_ctl(EPOLL_CTL_DEL, 已关闭fd) 导致 EBADF / segfault。
    // Channel 析构 → Remove() → epoll_ctl(EPOLL_CTL_DEL) 自然完成清理，
    // _eventfd 本身是 int，无析构函数，由 OS 在进程退出时回收。
}

void EventLoop::Start() {
    // EventLoop 可能在别的线程构造、在当前线程 Start（如 TcpServer 的 base loop），
    // 以 Start 线程作为循环线程；seq_cst 保证与 Quit() 读取 thread_id / 写 _quit 的顺序
    _thread_id.store(std::this_thread::get_id(), std::memory_order_seq_cst);
    DLMUDUO_DEBUG("EventLoop::Start() tid=%lu",
              (unsigned long)std::hash<std::thread::id>()(std::this_thread::get_id()));
    _running.store(true, std::memory_order_relaxed);
    // 复用活跃事件缓冲，避免每轮循环重新分配；每轮先清空上一轮的 Channel*
    std::vector<Channel*> actives;
    while(!_quit) {
        actives.clear();
        _poller.Poll(&actives);
        for(auto &e : actives) {
            e->HandleEvent();
        }
        RunAllTask();
    }
    _running.store(false, std::memory_order_relaxed);
    // 退出前执行残留任务（如 Connection 的 Release 回调）
    RunAllTask();
}

void EventLoop::Quit() {
    _quit = true;
    if (!IsInLoop()) {
        WeakupEventfd();  // 跨线程调用：打断 epoll_wait
    }
}

// swap 到栈上再执行：减小临界区（只持有锁做 swap），避免在执行回调时持有锁导致死锁
void EventLoop::RunAllTask() {
    std::vector<Tasks> tmp;
    {
        std::unique_lock<std::mutex> _lock(_mutex);
        _task.swap(tmp);
    }
    _calling_task.store(true, std::memory_order_relaxed);
    for(auto &task : tmp) {
        task();
    }
    _calling_task.store(false, std::memory_order_relaxed);
}

int EventLoop::CreateEventfd() {
    //EFD_CLOEXEC禁止进程复制 EFD_NONBLOCK启动非阻塞
    int efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if(efd < 0) {
        DLMUDUO_ERROR("create eventfd failed");
        abort();
    }
    return efd;
}

void EventLoop::ReadEventfd() {
    uint64_t res = 0;
    int ret = read(_eventfd, &res, sizeof(res));
    if(ret < 0) {
        if(errno == EINTR || errno == EAGAIN) return;
        DLMUDUO_ERROR("read eventfd failed");
        abort();
    }
}

void EventLoop::WeakupEventfd() {
    uint64_t val = 1;
    int ret = write(_eventfd, &val, sizeof(val));//写入触发可读事件
    if(ret < 0) {
        if(errno == EINTR) return;
        DLMUDUO_ERROR("write eventfd failed");
        abort();
    }
}

void EventLoop::RunInLoop(const Tasks& t) {
    if(IsInLoop()) return t();
    return TasksInLoop(t);//压入任务池
}

void EventLoop::RunInLoop(Tasks&& t) {
    if(IsInLoop()) return t();
    return TasksInLoop(std::move(t));//压入任务池
}

void EventLoop::TasksInLoop(const Tasks& t) {
    {
        std::unique_lock<std::mutex> _lock(_mutex);
        _task.push_back(t);
    }
    // 在 loop 线程处理事件时，本轮事件处理完会立刻 RunAllTask，无需唤醒；
    // Start 前或正在执行任务队列时（任务内继续入队）仍需 eventfd 唤醒
    if (!IsInLoop() || !_running.load(std::memory_order_relaxed) ||
        _calling_task.load(std::memory_order_relaxed))
        WeakupEventfd();//唤醒有可能因为没有事件就绪而造成的epoll阻塞
}

void EventLoop::TasksInLoop(Tasks&& t) {
    {
        std::unique_lock<std::mutex> _lock(_mutex);
        _task.push_back(std::move(t));
    }
    // 在 loop 线程处理事件时，本轮事件处理完会立刻 RunAllTask，无需唤醒；
    // Start 前或正在执行任务队列时（任务内继续入队）仍需 eventfd 唤醒
    if (!IsInLoop() || !_running.load(std::memory_order_relaxed) ||
        _calling_task.load(std::memory_order_relaxed))
        WeakupEventfd();//唤醒有可能因为没有事件就绪而造成的epoll阻塞
}

bool EventLoop::IsInLoop() {
    return (_thread_id.load(std::memory_order_seq_cst) == std::this_thread::get_id());
}

void EventLoop::UpdateEvent(Channel* channel) {
    _poller.UpdateEvent(channel);
}

void EventLoop::RemoveEvent(Channel* channel) {
    _poller.RemoveEvent(channel);
}

TimerId EventLoop::runAfter(double seconds, const TaskFunc& cb) {
    return _timerqueue.addTimer(cb, seconds);
}

TimerId EventLoop::runEvery(double seconds, const TaskFunc& cb) {
    return _timerqueue.addRepeatTimer(cb, seconds);
}

void EventLoop::cancel(TimerId id) {
    _timerqueue.cancel(id);
}

void EventLoop::TimerAdd(uint64_t id, uint32_t delay, const TaskFunc& cb) {
    _timerqueue.addTimerWithId(id, cb, static_cast<double>(delay));
}

void EventLoop::TimerReflesh(uint64_t id) {
    _timerqueue.refresh(id);
}

void EventLoop::TimerCancel(uint64_t id) {
    _timerqueue.cancel(id);
}

bool EventLoop::HasTimer(uint64_t id) {
    return _timerqueue.hasTimer(id);
}

void EventLoop::AssertInLoop() {
    assert(IsInLoop());
}
