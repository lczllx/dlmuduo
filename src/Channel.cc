#include "../include/Channel.hpp"
#include "../include/EventLoop.hpp"
#include "log_system/lcz_log.h"

Channel::Channel(EventLoop *loop, int fd) 
    : _loop(loop), _fd(fd), _events(0), _revents(0) {}

void Channel::EnableRead() { 
    _events |= EPOLLIN; 
    Update(); 
}

void Channel::EnableWrite() { 
    if (_events & EPOLLOUT) return;
    _events |= EPOLLOUT; 
    Update(); 
}

void Channel::DisableRead() { 
    _events &= ~EPOLLIN; 
    Update(); 
}

void Channel::DisableWrite() { 
    if ((_events & EPOLLOUT) == 0) return;
    _events &= ~EPOLLOUT; 
    Update(); 
}

void Channel::DisableAll() { 
    _events = 0; 
    Update(); 
}

void Channel::Remove() { 
    _loop->RemoveEvent(this); 
}

void Channel::Update() { 
    _loop->UpdateEvent(this); 
}

void Channel::HandleEvent() {
    // 回调可能销毁本对象：TcpClient 建连成功时在 handleWrite 里移除并 reset
    // 这个临时 channel，随后 _write_cb 返回。每个分支只在调用回调前快照
    // 本分支还会用到的回调，回调返回后不再读 this 的成员。
    const int revents = _revents;
    // 错误事件优先处理
    if (revents & EPOLLERR)
    {
        const std::function<void()> error_cb = _error_cb;
        if (error_cb) error_cb();
        // 通常错误后需要关闭连接，但这里是否立即返回取决于业务
        // 如果错误后连接已经不可用，那么应该返回，不再处理其他事件
        return;
    }
    // 对端关闭连接（或者半关闭）且没有数据可读，通常表示连接已经关闭
    // EPOLLRDHUP 需要显式在 epoll 事件中注册，且不是所有系统都支持
    if (revents & EPOLLRDHUP)
    {
        const bool need_read = (revents & EPOLLIN) == 0;
        std::function<void()> read_cb;
        if (need_read) read_cb = _read_cb;
        const std::function<void()> close_cb = _close_cb;
        if (need_read && read_cb) read_cb();  // 尝试最后一次读取
        if (close_cb) close_cb();
        return;
    }
    // 挂起事件，表示连接已经挂起，无法再进行读写
    if (revents & EPOLLHUP)
    {
        // 在完全关闭前，尝试最后读取一次数据
        const bool need_read = (revents & EPOLLIN) == 0;
        std::function<void()> read_cb;
        if (need_read) read_cb = _read_cb;
        const std::function<void()> close_cb = _close_cb;
        if (need_read && read_cb) read_cb();
        if (close_cb) close_cb();
        return;
    }
    const bool readable = (revents & EPOLLIN) || (revents & EPOLLPRI);
    const bool writable = (revents & EPOLLOUT) != 0;
    // 任意事件回调最后执行，但必须在前面任意回调可能销毁 this 之前先快照
    std::function<void()> read_cb;
    std::function<void()> write_cb;
    if (readable) read_cb = _read_cb;
    if (writable) write_cb = _write_cb;
    const std::function<void()> event_cb = _event_cb;
    // 读事件（包括普通数据和带外数据）
    if (readable)
    {
        if (read_cb) read_cb();
    }
    // 写事件
    if (writable)
    {
        if (write_cb) write_cb();
    }
    // 任意事件回调
    if (event_cb) event_cb();
}
