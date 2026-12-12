# CMakeLists.txt — ShitEngine 工作区根
cmake_minimum_required(VERSION 3.20)
project(ShitEngine VERSION 1.4.2 LANGUAGES C CXX)

# UTF-8
if(MSVC)
    add_compile_options(/utf-8)
endif()

# MSVC 热重载
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

# MinGW: 允许 COFF 目标文件超过 65535 段
if(MINGW)
    set(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS} -Wa,-mbig-obj")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wa,-mbig-obj")
endif()

# 输出目录
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# Tools 可选（默认 OFF：libClang 路径硬编码，强制 ON 会导致无该依赖的环境配置失败）
# 必须在 Engine 之前：Engine 会检测 reflect 目标并建立依赖
option(BUILD_TOOLS "构建工具项目（ReflectionScanner 等）" OFF)
if(BUILD_TOOLS)
    add_subdirectory(Tools/ReflectionScanner)
    # 加载反射扫描配置（system include/resource dir 检测 + setup_reflection_scan 函数）
    # 在此 include 以便 Engine 子目录能调用 setup_reflection_scan()
    include(${CMAKE_SOURCE_DIR}/Tools/ReflectionScanner/ReflectionScanSetup.cmake)
elseif(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # 仅在顶层项目且未启用工具时提醒，FetchContent 消费者不打印
    message(WARNING
        "BUILD_TOOLS=OFF：反射 .gen.h 不会自动重新生成（使用已提交的生成代码）。\n"
        "  修改带 SHIT_REFLECT 的头文件后，请重新配置以启用自动生成：\n"
        "    cmake -B <build> -DBUILD_TOOLS=ON\n"
        "  配置后构建即自动重扫；也可用 cmake --build . --target run-reflectionscanner\n"
        "  强制单次重扫（注意：该目标仅在 BUILD_TOOLS=ON 配置下存在）。")
endif()

# Engine 库（检测 BUILD_TOOLS 决定是否自动运行 ReflectionScanner）
add_subdirectory(Engine)

# Runtime 宿主程序（动态加载插件 DLL）
set(BUILD_RUNTIME ON CACHE BOOL "构建 Runtime 宿主程序（本地开发默认开启）")
if(BUILD_RUNTIME)
    add_subdirectory(Runtime)
endif()

# 编辑器（Qt6：检测到 Qt 才构建。Qt kit 下自动启用；MinGW/CI 无 Qt 自动跳过）
option(BUILD_EDITOR "构建 Qt 编辑器（需 Qt6）" ON)
if(BUILD_EDITOR)
    find_package(QT NAMES Qt6 Qt5 QUIET COMPONENTS Widgets)
    if(QT_FOUND)
        message(STATUS "检测到 Qt${QT_VERSION_MAJOR}，构建编辑器（Editor）")
        add_subdirectory(Editor)
    else()
        message(STATUS "BUILD_EDITOR=ON 但未检测到 Qt，跳过编辑器")
    endif()
endif()

# C# 脚本宿主（ShitScriptHost.dll，阶段 3.1）
#
# **可选**：需要 .NET SDK + host pack（nethost）。找不到时该子目录自行打印
# 一行说明并跳过，引擎与 C++ 插件完全不受影响 —— 引擎侧 ScriptBridge 加载不到
# 宿主 DLL 时按"脚本不可用"降级，这是设计好的路径（见 ScriptBridge.h）。
# 放在 Engine 之后（它要 include Engine 的 C ABI 头）、**Tests 之前**
#（Tests 里的 scripthost_smoke 目标依赖本 target 存在与否）。
add_subdirectory(Scripting/src/ShitScriptHost.Native)

# 单元测试（doctest + ctest）
# 默认 ON：测试是纯本地构建产物，不进入 SDK 打包，对下游零影响；
# CI 只需 `ctest --test-dir <build>` 即可。用 -DBUILD_TESTS=OFF 可关闭。
option(BUILD_TESTS "构建单元测试（doctest + ctest）" ON)
if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(Tests)
endif()

# ── 反射扫描伞形目标（须在 Engine 之后，reflect-engine 已创建）──
if(BUILD_TOOLS)
    set(_REFLECT_DEPS "")
    set(_REFLECT_FORCE_DEPS "")
    foreach(_t reflect-engine)
        if(TARGET ${_t})
            list(APPEND _REFLECT_DEPS ${_t})
        endif()
    endforeach()
    foreach(_t run-reflectionscanner-engine)
        if(TARGET ${_t})
            list(APPEND _REFLECT_FORCE_DEPS ${_t})
        endif()
    endforeach()
    if(_REFLECT_DEPS)
        add_custom_target(reflect DEPENDS ${_REFLECT_DEPS})
    endif()
    if(_REFLECT_FORCE_DEPS)
        add_custom_target(run-reflectionscanner DEPENDS ${_REFLECT_FORCE_DEPS})
    endif()
endif()
