#主配置文件，负责整个项目的构建配置
cmake_minimum_required(VERSION 3.16)

# 是否作为顶层项目独立构建；被宿主工程(如 lyqtRpc)作为子目录引入时只构建 lczmuduo 静态库，
# 不重复 project()/全局 C++ 标准/构建类型/输出目录，避免覆盖宿主的这些全局配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(LCZMUDUO_TOP_LEVEL ON)
else()
    set(LCZMUDUO_TOP_LEVEL OFF)
endif()

if(LCZMUDUO_TOP_LEVEL)
    project(lczmuduo)

    # 构建选项
    option(BUILD_APPS "Build example and server applications" ON)
    option(BUILD_TESTS "Build unit tests (requires network for GTest download)" OFF)

    # C++ 标准
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)

    # 位置无关代码（静态库需要）
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)

    # 生成 compile_commands.json（IDE/LSP 需要）
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

    # 编译警告（仅 GCC/Clang）
    add_compile_options($<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall> $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wextra>)

    # 构建类型默认值
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    endif()
    set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO} -fno-omit-frame-pointer")

    # 输出目录
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/lib)
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/lib)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/bin)
endif()

# 线程库
find_package(Threads REQUIRED)

# log_system 外部依赖（git submodule）：与 dlmuduo 接入 lyqtRpc 的方式一致，
# 通过 add_subdirectory 引入头文件库目标 lcz::log_system；宿主工程已提供该目标时
# 直接复用，避免重复定义。
if(NOT TARGET lcz::log_system)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/log_system/CMakeLists.txt")
        message(FATAL_ERROR
            "log_system 子模块未初始化：请运行 git submodule update --init --recursive")
    endif()
    add_subdirectory(log_system)
endif()

# 加载子目录（静态库 lczmuduo）
add_subdirectory(src)

# 示例/测试/安装只在独立构建时进行
if(LCZMUDUO_TOP_LEVEL)
    if(BUILD_APPS)
        add_subdirectory(example)
        add_subdirectory(net)
    endif()
    if(BUILD_TESTS)
        # 必须在顶层调用，ctest 才能从 build 根目录发现 tests/ 里的用例
        enable_testing()
        add_subdirectory(tests)
    endif()

    # 安装头文件（同时匹配 .hpp 和 .h）
    install(DIRECTORY include/
        DESTINATION include/lczmuduo
        FILES_MATCHING
        PATTERN "*.hpp"
        PATTERN "*.h"
    )

    # 安装外部日志依赖头文件：公开头文件以 "log_system/lcz_log.h" 引用，
    # 与独立 log_system 安装布局一致放到 include/log_system 下，保证下游用
    # -I<prefix>/include 时可直接包含。
    install(DIRECTORY log_system/include/
        DESTINATION include
        FILES_MATCHING
        PATTERN "*.hpp"
        PATTERN "*.h"
    )

    # 安装路径前缀
    if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
        set(CMAKE_INSTALL_PREFIX "/usr/local" CACHE PATH "Install path prefix" FORCE)
    endif()
endif()
