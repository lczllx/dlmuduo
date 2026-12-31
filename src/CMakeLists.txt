#构建muduo静态库
# 源文件目录的CMakeLists.txt
set(SOURCES
    Acceptor.cc
    Buffer.cc
    Channel.cc
    Connection.cc
    EventLoop.cc
    InetAddress.cc
    LoopThread.cc
    LoopThreadPool.cc
    Poller.cc
    Socket.cc
    TcpClient.cc
    TcpServer.cc
    Timer.cc
    muduo_server_init.cc
)

# 创建静态库
add_library(lczmuduo STATIC ${SOURCES})

# 库的公开头文件目录（链接此库的目标自动获得 include 路径）
target_include_directories(lczmuduo
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>
        $<INSTALL_INTERFACE:include/lczmuduo>
)

# C++20：日志系统头文件使用 std::string_view / std::span / std::jthread，
# 作为子目录引入时也向使用方传播该标准要求
target_compile_features(lczmuduo PUBLIC cxx_std_20)

# 线程库（替代裸 pthread）；log_system 是公开头文件依赖，需传递其 include 路径与 fmt/jsoncpp
target_link_libraries(lczmuduo PUBLIC Threads::Threads lcz::log_system)

# 安装静态库
install(TARGETS lczmuduo
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
)
