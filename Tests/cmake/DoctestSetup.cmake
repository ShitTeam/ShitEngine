# ============================================================================
# doctest —— 单元测试框架（header-only，零运行时依赖）
#
# 遵循与其它依赖一致的「本地 vendored → 在线获取」两级回退：
#   Engine/external/doctest/doctest/doctest.h 存在 → 直接用（离线开发/CI 缓存）
#   否则 → FetchContent 在线拉取（CI 全新 clone、外部贡献者）
#
# 为什么是 doctest 而不是 Catch2 / GTest：
#   - 单头文件，321KB，vendored 成本可忽略；加入构建只需一条 include 路径；
#   - 编译快（GTest 的宏展开在 20+ 测试文件时明显拖慢 CI）；
#   - 无 main 冲突：DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN 只在一个 TU 定义。
#
# 注意：Engine/external/ 在 .gitignore 内，所以本地 vendored 副本**不入库**，
# CI 会走 FetchContent 分支——两条路径都必须可用。
# ============================================================================

set(_DOCTEST_LOCAL "${CMAKE_SOURCE_DIR}/Engine/external/doctest/doctest/doctest.h")
set(_DOCTEST_VERSION "v2.4.11")

if(EXISTS "${_DOCTEST_LOCAL}")
    message(STATUS "doctest: 使用本地 vendored 头文件 (${_DOCTEST_LOCAL})")
    add_library(doctest INTERFACE)
    add_library(doctest::doctest ALIAS doctest)
    target_include_directories(doctest INTERFACE
        "${CMAKE_SOURCE_DIR}/Engine/external/doctest")
else()
    message(STATUS "doctest: 本地未 vendored，在线获取 ${_DOCTEST_VERSION}")
    include(FetchContent)

    # ── CMake 4.x 兼容（关键：只下载源码，**不执行** doctest 自己的 CMakeLists）──
    # doctest v2.4.11 的 CMakeLists.txt 第一行是 `cmake_minimum_required(VERSION 3.0)`。
    # CMake 4.0 起**移除**了对 <3.5 的兼容性，于是配置阶段直接报错：
    #   Compatibility with CMake < 3.5 has been removed from CMake.
    # 这条路径只在「未 vendored」时走到，本机（已 vendored）永远看不见它，
    # 而 CI 全新 clone 必然走这条路径 —— windows-2025 / macos-15 预装 CMake 4.x
    # 会红、ubuntu 的 apt cmake 还是 3.28 会绿，表现成「只有非 Linux 平台失败」。
    #
    # 修法：doctest 是**纯 header-only**（所有测试只 `#include <doctest/doctest.h>`），
    # 我们从来只用它一个头文件，不需要它的任何构建逻辑。因此用
    # `FetchContent_Populate` 只**下载**源码，然后自己建 INTERFACE 目标 ——
    # 从头到尾不 add_subdirectory(doctest)，那条 <3.5 的 cmake_minimum_required
    # 就永远不会被读到。相比 `CMAKE_POLICY_VERSION_MINIMUM` 垫片，这个做法
    # 对**任何** CMake 版本都免疫，也不必依赖 CMake 的过渡开关长期存在。
    FetchContent_Declare(
        doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        ${_DOCTEST_VERSION}
        GIT_SHALLOW    TRUE
        GIT_PROGRESS   TRUE
    )
    # 只下载、不 configure：`FetchContent_Populate` 是唯一能做到这点的入口。
    # CMake 3.30 起它被标记弃用（CMP0169），但替代品 `FetchContent_MakeAvailable`
    # 恰恰会 add_subdirectory —— 也就是我们**要避开**的那一步。因此这里显式把
    # CMP0169 置为 OLD 来消除警告；策略名只在 3.30+ 存在，故按版本判断。
    if(POLICY CMP0169)
        cmake_policy(SET CMP0169 OLD)
    endif()
    FetchContent_GetProperties(doctest)
    if(NOT doctest_POPULATED)
        FetchContent_Populate(doctest)
    endif()

    # 自己建目标：头文件搜索根是源码目录（其下有 doctest/doctest.h）。
    add_library(doctest INTERFACE)
    target_include_directories(doctest INTERFACE "${doctest_SOURCE_DIR}")
    add_library(doctest::doctest ALIAS doctest)
endif()

# doctest::doctest 目标统一存在（两条分支都提供）
if(NOT TARGET doctest::doctest)
    message(FATAL_ERROR
        "doctest 目标创建失败（本地与在线获取均未成功）。\n"
        "  离线环境请把 doctest.h 放到 Engine/external/doctest/doctest/doctest.h\n"
        "  （该目录被 .gitignore 忽略，需本地手动放置；CI 走 FetchContent）")
endif()
