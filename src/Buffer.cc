#include "../include/Buffer.hpp"
#include <arpa/inet.h>
#include <sys/uio.h>
#include <cerrno>

Buffer::Buffer() : _read_idx(0), _write_idx(0), _buffer(BUFFER_DEFAULT_SIZE) {}

char *Buffer::Begin() { return &*_buffer.begin(); }

void Buffer::MoveReadoffset(uint64_t len)
{
    if (len == 0)
        return;
    assert(len <= ReadableBytes());
    if (len == ReadableBytes())
        clear(); // 全部读完，下一次 readv 直接复用整块空间
    else
        _read_idx += len;
}

void Buffer::MoveWriteoffset(uint64_t len)
{
    if (len == 0)
        return;
    assert(len <= TailIdleSize());
    _write_idx += len;
}

// 缓冲区整理策略（避免不必要的扩容）：
// 1. 尾部空间够 → 不操作
// 2. 头部+尾部空间够 → std::copy 将可读数据搬到起始位置，归并碎片
// 3. 以上都不够 → 按 2 倍几何扩容，至少容纳 _write_idx + len
void Buffer::EnsureWritableBytes(uint64_t len)
{
    if (TailIdleSize() >= len)
        return;
    if (HeadIdleSize() + TailIdleSize() >= len)
    {
        uint64_t rez = ReadableBytes();
        std::copy(GetReadPtr(), GetReadPtr() + rez, Begin());
        _read_idx = 0;
        _write_idx = rez;
    }
    else
    {
        uint64_t required = _write_idx + len;
        uint64_t new_size = _buffer.size() * 2;
        if (new_size < required)
            new_size = required;
        _buffer.resize(new_size);//空间不够就按几何倍数扩容
    }
}

ssize_t Buffer::readFd(int fd, int* savedErrno)
{
    char extrabuf[65536];
    struct iovec vec[2];
    const size_t writable = TailIdleSize();
    vec[0].iov_base = GetWritePtr();
    vec[0].iov_len = writable;
    vec[1].iov_base = extrabuf;
    vec[1].iov_len = sizeof(extrabuf);
    const int iovcnt = (writable < sizeof(extrabuf)) ? 2 : 1;
    const ssize_t n = ::readv(fd, vec, iovcnt);
    if (n < 0)
    {
        *savedErrno = errno;
    }
    else if (static_cast<size_t>(n) <= writable)
    {
        _write_idx += n;
    }
    else
    {
        _write_idx += writable;
        WriteAndpush(extrabuf, n - writable);
    }
    return n;
}

void Buffer::Write(const void *data, uint64_t len)
{
    if (len == 0)
        return;
    EnsureWritableBytes(len);
    const char *tmp = (const char *)data;
    std::copy(tmp, tmp + len, GetWritePtr());
}
//
void Buffer::WriteAndpush(const void *data, uint64_t len)
{
    Write(data, len);
    MoveWriteoffset(len);
}
void Buffer::Writestring(const std::string &data)
{
    Write(data.c_str(), data.size());
}
void Buffer::WritestringAndpush(const std::string &data)
{
    Writestring(data);
    MoveWriteoffset(data.size());
}
void Buffer::WriteBuffer(Buffer &data)
{
    Write(data.GetReadPtr(), data.ReadableBytes());
}
void Buffer::WriteBufferAndpush(Buffer &data)
{
    WriteBuffer(data);
    MoveWriteoffset(data.ReadableBytes());
}
void Buffer::Read(void *buf, uint64_t len)
{
    assert(len <= ReadableBytes());

    std::copy(GetReadPtr(), GetReadPtr() + len, (char *)buf);
}
std::string Buffer::ReadAsstring(uint64_t len)
{
    assert(len <= ReadableBytes());
    std::string str;
    str.resize(len);
    Read(&str[0], len);
    return str;
}
void Buffer::ReadAndpop(void *buf, uint64_t len)
{
    Read(buf, len);
    MoveReadoffset(len);
}
std::string Buffer::ReadAsstringandpop(uint64_t len)
{
    assert(len <= ReadableBytes());
    std::string str = ReadAsstring(len);
    MoveReadoffset(len);
    return str;
}

int32_t Buffer::peekInt32()
{
    assert(ReadableBytes() >= sizeof(int32_t));
    int32_t be32 = 0;
    std::memcpy(&be32, GetReadPtr(), sizeof(be32));
    return ntohl(be32);
}

int32_t Buffer::readInt32()
{
    int32_t result = peekInt32();
    MoveReadoffset(sizeof(int32_t));
    return result;
}

void Buffer::retrieveInt32()
{
    MoveReadoffset(sizeof(int32_t));
}

std::string Buffer::retrieveAsString(uint64_t len)
{
    std::string result = ReadAsstring(len);
    MoveReadoffset(len);
    return result;
}

char *Buffer::FindcrLf() // 寻找换行字符
{
    char *res = (char *)memchr(GetReadPtr(), '\n', ReadableBytes());
    return res;
}
std::string Buffer::GetLine()
{
    char *pos = FindcrLf();
    if (pos == NULL)
        return "";
    return ReadAsstring(pos - GetReadPtr() + 1); //+1把后面的换行字符也提取出来
}
std::string Buffer::GetLineAndPop()
{
    std::string str = GetLine();
    MoveReadoffset(str.size());
    return str;
}
// 清理功能（重置缓冲区状态）
void Buffer::clear()
{
    _read_idx = _write_idx = 0;
}
