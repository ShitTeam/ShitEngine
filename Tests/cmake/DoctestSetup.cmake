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
    FetchContent_Declare(
        doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        ${_DOCTEST_VERSION}
        GIT_SHALLOW    TRUE
        GIT_PROGRESS   TRUE
    )
    # doctest 自带 CMakeLists 会注册自己的测试与 main-lib 目标，关掉避免污染。
    # 注意：即使如此它仍会创建 `doctest` / `doctest::doctest` 目标。
    set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
    set(DOCTEST_WITH_MAIN_LIB OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(doctest)
    # 不同版本的 doctest CMakeLists 对 target 命名略有差异（有的只给 `doctest`，
    # 有的给 `doctest::doctest`）。统一补齐，保证下方使用点只有一种写法。
    if(NOT TARGET doctest::doctest)
        if(TARGET doctest)
            add_library(doctest::doctest ALIAS doctest)
        else()
            # 兜底：连 `doctest` 目标都没有（例如上游改成纯 INTERFACE 说明），
            # 直接用 fetched 源码目录手工建 INTERFACE 目标
            FetchContent_GetProperties(doctest)
            if(doctest_SOURCE_DIR)
                add_library(doctest INTERFACE)
                target_include_directories(doctest INTERFACE "${doctest_SOURCE_DIR}")
                add_library(doctest::doctest ALIAS doctest)
            endif()
        endif()
    endif()
endif()

# doctest::doctest 目标统一存在（两条分支都提供）
if(NOT TARGET doctest::doctest)
    message(FATAL_ERROR
        "doctest 目标创建失败（本地与在线获取均未成功）。\n"
        "  离线环境请把 doctest.h 放到 Engine/external/doctest/doctest/doctest.h\n"
        "  （该目录被 .gitignore 忽略，需本地手动放置；CI 走 FetchContent）")
endif()
