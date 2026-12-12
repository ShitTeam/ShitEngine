# ═══════════════════════════════════════════════════════════════════════════
# ShitScriptHost —— C# 脚本宿主（阶段 3.1）
#
# 产物是一个**原生 DLL**（导出 `Shit_CreateScriptHostApi`），内部 boot CoreCLR
# 并把逻辑转给 `ShitScriptHost.Managed`（托管程序集）。
#
# ── 为什么必须是原生 DLL 而不是托管类库 ───────────────────────────────────
# 引擎用 `LoadLibrary` + `GetProcAddress` 拿 `Shit_CreateScriptHostApi`，
# 那必须是原生导出符号。托管类库的 `.dll` 里没有可供 GetProcAddress 解析的
# 导出表（它是一个 PE 文件，但导出表里只有 CLR 的入口，不是我们的函数）。
# 因此这一层原生 shim 无法省略 —— 它的全部职责就是"boot CLR + 转发一次调用"。
#
# ── 依赖（nethost / hostfxr）─────────────────────────────────────────────
# nethost 是 .NET 官方提供的"找到 hostfxr 并启动它"的库。它需要：
#   nethost.h + libnethost.lib + nethost.dll
# 这些由 `Microsoft.NETCore.App.Host.win-x64` NuGet 包（SDK 自带）提供，
# 本机路径：C:\Program Files\dotnet\packs\Microsoft.NETCore.App.Host.win-x64\<ver>
#
# ── 为什么整个 target 是可选的（默认 ON 但找不到 .NET 就跳过）────────────
# 引擎必须能在**完全没有 .NET 的机器**上配置和编译（CI 四平台、纯 C++ 项目）。
# 因此这里不把 .NET 变成硬依赖：找不到就打印一行说明并跳过，
# 引擎侧 `ScriptBridge` 加载不到宿主 DLL 时按"脚本不可用"降级（这是设计好的路径）。
# ═══════════════════════════════════════════════════════════════════════════

option(BUILD_SCRIPT_HOST "构建 C# 脚本宿主 ShitScriptHost.dll（需要 .NET SDK）" ON)

if(NOT BUILD_SCRIPT_HOST)
    message(STATUS "跳过 C# 脚本宿主（BUILD_SCRIPT_HOST=OFF）")
    return()
endif()

# ── 定位 .NET 安装根目录 ──────────────────────────────────────────────────
# 从 `dotnet` 可执行推断，而不是硬编码 "C:/Program Files/dotnet"：
# 用户可能装在别处（D:\dotnet、用户目录、CI 的 setup-dotnet 路径）。
find_program(DOTNET_EXECUTABLE NAMES dotnet)

if(NOT DOTNET_EXECUTABLE)
    message(STATUS "跳过 C# 脚本宿主：未找到 dotnet（引擎与 C++ 插件不受影响）")
    return()
endif()

get_filename_component(DOTNET_ROOT_CANDIDATE "${DOTNET_EXECUTABLE}" DIRECTORY)

# 校验它确实是 .NET 根（含 shared/Microsoft.NETCore.App 与 host/fxr）
if(NOT EXISTS "${DOTNET_ROOT_CANDIDATE}/shared/Microsoft.NETCore.App")
    message(STATUS "跳过 C# 脚本宿主：${DOTNET_ROOT_CANDIDATE} 不像 .NET 安装根目录")
    return()
endif()

set(DOTNET_ROOT "${DOTNET_ROOT_CANDIDATE}")

# ── 定位 nethost（host pack）──────────────────────────────────────────────
# host pack 的版本目录随 SDK 走，这里 glob 取最新的一个。
file(GLOB _NETHOST_PACKS "${DOTNET_ROOT}/packs/Microsoft.NETCore.App.Host.win-x64/*")
set(NETHOST_DIR "")
foreach(_pack IN LISTS _NETHOST_PACKS)
    if(EXISTS "${_pack}/runtimes/win-x64/native/libnethost.lib")
        set(NETHOST_DIR "${_pack}/runtimes/win-x64/native")
    endif()
endforeach()

if(NOT NETHOST_DIR)
    message(STATUS "跳过 C# 脚本宿主：未找到 nethost（需要 Microsoft.NETCore.App.Host.win-x64 包）")
    return()
endif()

message(STATUS "C# 脚本宿主：.NET 根 = ${DOTNET_ROOT}")
message(STATUS "C# 脚本宿主：nethost = ${NETHOST_DIR}")

# ── 目标 ──────────────────────────────────────────────────────────────────
add_library(ShitScriptHost SHARED
    "src/ShitScriptHostNative.cpp"
)

target_include_directories(ShitScriptHost PRIVATE
    "${NETHOST_DIR}"
    # 引擎 C ABI 头：本文件在 Scripting/src/ShitScriptHost.Native/，
    # 仓库根在 ../../..（三级：Native → src → Scripting → 根）
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../Engine/include"
)

# 导出宏：头文件靠它决定 dllexport/dllimport
target_compile_definitions(ShitScriptHost PRIVATE SHIT_SCRIPT_HOST_EXPORTS)

target_link_libraries(ShitScriptHost PRIVATE
    "${NETHOST_DIR}/libnethost.lib"
    "${NETHOST_DIR}/nethost.lib"
)

# 产物命名：与引擎 DLL 一致 —— 无 lib 前缀、无 -d 后缀（Debug/Release 同名）。
# 理由见 Engine/CMakeLists.txt 的说明：加载器按名字复用进程内模块，
# 命名漂移会让 LoadLibrary 报 126。
set_target_properties(ShitScriptHost PROPERTIES
    OUTPUT_NAME "ShitScriptHost"
    PREFIX ""
    CXX_STANDARD 20
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(MSVC)
    target_compile_options(ShitScriptHost PRIVATE /utf-8)
endif()

# ── 托管程序集构建 ────────────────────────────────────────────────────────
# 用 `dotnet build` 产出 ShitScriptHost.Managed.dll + ShitEngine.Scripting.dll，
# 并拷到 bin/（与原生 DLL 同目录，宿主按自己所在目录找它们）。
set(_MANAGED_PROJ "${CMAKE_CURRENT_SOURCE_DIR}/../ShitScriptHost.Managed/ShitScriptHost.Managed.csproj")
set(_MANAGED_OUT "${CMAKE_BINARY_DIR}/bin")

# 显式 `-o` 指定托管产物落点，**不要猜** `bin/<Config>/net10.0`。
# 踩过的坑：ShitScriptHost.Managed 带 `EnableDynamicLoading=true`，
# SDK 会按 RID 决定输出子目录（本机同时存在 `bin/Release/net10.0` 与
# `bin/x64/Release/net10.0`），而 `dotnet build` 对"已是最新"的工程可能
# 什么都不写。结果是本地恰好命中、CI 上 copy_directory 报
#   Error copying directory ... The system cannot find the path specified.
# 而前一行 `dotnet build` 明明打印了 "Build succeeded / 0 Error(s)" ——
# 一个典型的「成功日志 + 失败路径」。用具名输出目录消除这个不确定性。
set(_MANAGED_ARTIFACTS "${CMAKE_CURRENT_BINARY_DIR}/managed-out")
file(MAKE_DIRECTORY "${_MANAGED_ARTIFACTS}")

add_custom_command(TARGET ShitScriptHost POST_BUILD
    COMMAND "${DOTNET_EXECUTABLE}" build "${_MANAGED_PROJ}"
            -c $<IF:$<CONFIG:Debug>,Debug,Release>
            --nologo -v quiet
            -o "${_MANAGED_ARTIFACTS}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${_MANAGED_ARTIFACTS}"
            "${_MANAGED_OUT}"
    COMMENT "构建 C# 脚本宿主托管程序集并拷到 bin/"
)

# ── 运行时依赖：nethost.dll 必须与 ShitScriptHost.dll 同目录 ──────────────
add_custom_command(TARGET ShitScriptHost POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${NETHOST_DIR}/nethost.dll"
            "${_MANAGED_OUT}/nethost.dll"
    COMMENT "拷贝 nethost.dll"
)

# ── 安装（SDK 打包：编辑器「导出游戏」需要它）────────────────────────────
include(GNUInstallDirs)
install(TARGETS ShitScriptHost RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES "${NETHOST_DIR}/nethost.dll" DESTINATION ${CMAKE_INSTALL_BINDIR})
