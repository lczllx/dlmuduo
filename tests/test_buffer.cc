#include <gtest/gtest.h>
#include "Buffer.hpp"
#include <cerrno>
#include <fcntl.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace {
uint64_t Capacity(Buffer& buf) {
    return buf.HeadIdleSize() + buf.ReadableBytes() + buf.TailIdleSize();
}
}  // namespace

TEST(Buffer, InitialState) {
    Buffer buf;
    EXPECT_EQ(buf.ReadableBytes(), 0);
    EXPECT_EQ(buf.HeadIdleSize(), 0);
    EXPECT_GE(buf.TailIdleSize(), BUFFER_DEFAULT_SIZE);
}

TEST(Buffer, WriteAndRead) {
    Buffer buf;
    const char* msg = "hello";
    buf.WriteAndpush(msg, 5);
    EXPECT_EQ(buf.ReadableBytes(), 5);
    char out[6] = {};
    buf.ReadAndpop(out, 5);
    EXPECT_STREQ(out, "hello");
    EXPECT_EQ(buf.ReadableBytes(), 0);
}

TEST(Buffer, WriteString) {
    Buffer buf;
    buf.WritestringAndpush(std::string("world"));
    EXPECT_EQ(buf.ReadableBytes(), 5);
    EXPECT_EQ(buf.ReadAsstringandpop(5), "world");
    EXPECT_EQ(buf.ReadableBytes(), 0);
}

TEST(Buffer, WriteBuffer) {
    Buffer a, b;
    a.WritestringAndpush("abc");
    b.WriteBufferAndpush(a);
    EXPECT_EQ(b.ReadableBytes(), 3);
    EXPECT_EQ(b.ReadAsstringandpop(3), "abc");
}

TEST(Buffer, EnsureWritable) {
    Buffer buf;
    // 写入超过默认容量
    std::string big(BUFFER_DEFAULT_SIZE + 100, 'x');
    buf.WritestringAndpush(big);
    EXPECT_EQ(buf.ReadableBytes(), big.size());
    EXPECT_EQ(buf.ReadAsstringandpop(big.size()), big);
}

TEST(Buffer, FindCrLf) {
    Buffer buf;
    buf.WritestringAndpush("line1\nline2");
    char* crlf = buf.FindcrLf();
    EXPECT_NE(crlf, nullptr);
    EXPECT_EQ(*crlf, '\n');
    // \n 位于 "line1" (5 字节) 之后
    EXPECT_EQ(crlf - buf.GetReadPtr(), 5);
}

TEST(Buffer, GetLine) {
    Buffer buf;
    buf.WritestringAndpush("first\nsecond\n");
    EXPECT_EQ(buf.GetLineAndPop(), "first\n");
    EXPECT_EQ(buf.GetLineAndPop(), "second\n");
}

TEST(Buffer, Clear) {
    Buffer buf;
    buf.WritestringAndpush("data");
    EXPECT_EQ(buf.ReadableBytes(), 4);
    buf.clear();
    EXPECT_EQ(buf.ReadableBytes(), 0);
    EXPECT_EQ(buf.HeadIdleSize(), 0);
}

TEST(Buffer, ReadBeyondBoundary) {
    Buffer buf;
    buf.WritestringAndpush("hi");
    char out[10];
    buf.ReadAndpop(out, 2);
    // 读空后再读应该什么都不发生（取决于实现，但不应崩溃）
    EXPECT_EQ(buf.ReadableBytes(), 0);
}

TEST(Buffer, EmptyOperations) {
    Buffer buf;
    EXPECT_EQ(buf.ReadAsstring(0), "");
    EXPECT_EQ(buf.FindcrLf(), nullptr);
    EXPECT_EQ(buf.GetLine(), "");
    buf.clear(); // 多次 clear 不应异常
    buf.clear();
}

TEST(Buffer, LargeData) {
    Buffer buf;
    std::string large(100000, 'A');
    buf.WritestringAndpush(large);
    EXPECT_EQ(buf.ReadableBytes(), 100000);
    std::string result = buf.ReadAsstringandpop(50000);
    EXPECT_EQ(result.size(), 50000);
    EXPECT_EQ(buf.ReadableBytes(), 50000);
}

TEST(Buffer, MoveOffsets) {
    Buffer buf;
    buf.WritestringAndpush("1234567890");
    buf.MoveReadoffset(3);
    EXPECT_EQ(buf.ReadableBytes(), 7);
    EXPECT_EQ(buf.ReadAsstringandpop(7), "4567890");
}

TEST(Buffer, FullDrainReusesCapacity) {
    Buffer buf;
    const std::string data(BUFFER_DEFAULT_SIZE + 1, 'x');
    buf.WritestringAndpush(data);
    const auto capacity = Capacity(buf);
    buf.MoveReadoffset(1);
    EXPECT_EQ(buf.HeadIdleSize(), 1u);
    EXPECT_EQ(buf.ReadableBytes(), data.size() - 1);

    buf.MoveReadoffset(buf.ReadableBytes());
    EXPECT_EQ(buf.HeadIdleSize(), 0u);
    EXPECT_EQ(buf.TailIdleSize(), capacity);
    EXPECT_EQ(buf.ReadableBytes(), 0u);
    buf.WritestringAndpush("next");
    EXPECT_EQ(buf.ReadAsstringandpop(4), "next");
    EXPECT_EQ(buf.TailIdleSize(), capacity);
}

TEST(Buffer, GeometricGrowth) {
    Buffer buf;
    EXPECT_EQ(Capacity(buf), uint64_t(BUFFER_DEFAULT_SIZE));

    std::string first(BUFFER_DEFAULT_SIZE, 'a');
    buf.WritestringAndpush(first);
    EXPECT_EQ(Capacity(buf), uint64_t(BUFFER_DEFAULT_SIZE));

    buf.WritestringAndpush("b");
    EXPECT_EQ(buf.ReadableBytes(), uint64_t(BUFFER_DEFAULT_SIZE) + 1);
    EXPECT_EQ(Capacity(buf), uint64_t(BUFFER_DEFAULT_SIZE) * 2);

    std::string pad(BUFFER_DEFAULT_SIZE - 1, 'c');
    buf.WritestringAndpush(pad);
    EXPECT_EQ(Capacity(buf), uint64_t(BUFFER_DEFAULT_SIZE) * 2);
    buf.WritestringAndpush("d");
    EXPECT_EQ(Capacity(buf), uint64_t(BUFFER_DEFAULT_SIZE) * 4);

    std::string all = buf.ReadAsstringandpop(buf.ReadableBytes());
    EXPECT_EQ(all.size(), size_t(BUFFER_DEFAULT_SIZE) * 2 + 1);
    EXPECT_EQ(all.front(), 'a');
    EXPECT_EQ(all[BUFFER_DEFAULT_SIZE - 1], 'a');
    EXPECT_EQ(all[BUFFER_DEFAULT_SIZE], 'b');
    EXPECT_EQ(all.back(), 'd');
}

TEST(Buffer, CompactionReusesHeadWithoutResize) {
    Buffer buf;
    buf.WritestringAndpush(std::string(512, 'h'));
    EXPECT_EQ(buf.ReadAsstringandpop(256), std::string(256, 'h'));
    EXPECT_EQ(buf.HeadIdleSize(), 256u);

    // head(256)+tail(512) 足够容纳 600 字节，应归并而不是扩容
    std::string tail(600, 't');
    buf.WritestringAndpush(tail);
    EXPECT_EQ(Capacity(buf), uint64_t(BUFFER_DEFAULT_SIZE));
    EXPECT_EQ(buf.HeadIdleSize(), 0u);
    EXPECT_EQ(buf.ReadableBytes(), 256u + 600u);

    std::string expect(256, 'h');
    expect += tail;
    EXPECT_EQ(buf.ReadAsstringandpop(buf.ReadableBytes()), expect);
}

TEST(Buffer, ReadFdSmallAndEof) {
    int sv[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);

    const char* msg = "hello";
    ASSERT_EQ(::write(sv[1], msg, 5), 5);
    Buffer buf;
    int savedErrno = 0;
    ssize_t n = buf.readFd(sv[0], &savedErrno);
    EXPECT_EQ(n, 5);
    EXPECT_EQ(Capacity(buf), uint64_t(BUFFER_DEFAULT_SIZE));
    EXPECT_EQ(buf.ReadAsstringandpop(buf.ReadableBytes()), "hello");

    ::close(sv[1]);
    savedErrno = 0;
    n = buf.readFd(sv[0], &savedErrno);
    EXPECT_EQ(n, 0); // 对端关闭返回 0，不写数据
    EXPECT_EQ(buf.ReadableBytes(), 0u);
    ::close(sv[0]);
}

TEST(Buffer, ReadFdCrossesTailAndGrowsGeometrically) {
    int sv[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    int sndbuf = 1 << 20;
    ASSERT_EQ(::setsockopt(sv[1], SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf)), 0);

    Buffer buf;
    std::string prefix(BUFFER_DEFAULT_SIZE - 4, 'p');
    buf.WritestringAndpush(prefix);
    ASSERT_EQ(buf.TailIdleSize(), uint64_t(4));

    std::string payload(70000, '\0');
    for (size_t i = 0; i < payload.size(); ++i)
        payload[i] = static_cast<char>('a' + (i % 26));
    ASSERT_EQ(::write(sv[1], payload.data(), payload.size()),
              static_cast<ssize_t>(payload.size()));

    int savedErrno = 0;
    ssize_t n = buf.readFd(sv[0], &savedErrno);
    const size_t first_read = 4 + 65536; // 可写尾部 + 栈上 extrabuf
    EXPECT_EQ(n, static_cast<ssize_t>(first_read));
    EXPECT_EQ(buf.ReadableBytes(), prefix.size() + first_read);
    // required(66560) 超过 2*1024，直接扩容到容纳全部已读数据
    EXPECT_EQ(Capacity(buf), prefix.size() + first_read);

    // 缓冲区已满且无头部空洞：下一轮只能走 extrabuf，追加时触发 2 倍扩容
    ssize_t rest = buf.readFd(sv[0], &savedErrno);
    const size_t remaining = payload.size() - first_read;
    ASSERT_EQ(rest, static_cast<ssize_t>(remaining));
    EXPECT_EQ(Capacity(buf), (prefix.size() + first_read) * 2);
    EXPECT_EQ(buf.ReadableBytes(), prefix.size() + payload.size());

    std::string expect = prefix + payload;
    EXPECT_EQ(buf.ReadAsstringandpop(buf.ReadableBytes()), expect);
    ::close(sv[0]);
    ::close(sv[1]);
}

TEST(Buffer, ReadFdSavesErrno) {
    Buffer buf;
    int savedErrno = 0;
    ssize_t n = buf.readFd(-1, &savedErrno);
    EXPECT_EQ(n, -1);
    EXPECT_EQ(savedErrno, EBADF);
    EXPECT_EQ(buf.ReadableBytes(), 0u);

    int sv[2];
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    int flags = ::fcntl(sv[0], F_GETFL, 0);
    ASSERT_GE(flags, 0);
    ASSERT_EQ(::fcntl(sv[0], F_SETFL, flags | O_NONBLOCK), 0);
    savedErrno = 0;
    n = buf.readFd(sv[0], &savedErrno);
    EXPECT_EQ(n, -1);
    EXPECT_TRUE(savedErrno == EAGAIN || savedErrno == EWOULDBLOCK);
    EXPECT_EQ(buf.ReadableBytes(), 0u);
    ::close(sv[0]);
    ::close(sv[1]);
}
