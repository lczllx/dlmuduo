# 示例程序目录的CMakeLists.txt
# 目标名不能叫 test（CTest 启用后是保留名），输出文件名仍保持 bin/test
add_executable(echo_server test.cc)
set_target_properties(echo_server PROPERTIES OUTPUT_NAME test)
target_link_libraries(echo_server lczmuduo)

# 十万并发连接压测客户端（不依赖 muduo，纯 socket+epoll）
add_executable(concurrent_test concurrent_test.cc)
