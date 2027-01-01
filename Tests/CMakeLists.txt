# ============================================================================
# ShitEngine 单元测试（doctest + ctest）
#
# 设计原则：
#   1. **必须能在无窗口/无 SDL_Init 环境运行**——CI 是 headless 的。因此测试
#      只覆盖「不依赖 GPU/声卡」的层面：反射元数据、序列化往返、固定步时序、
#      资产路径解析、对象树语义。渲染/音频靠人肉跑示例。
#   2. **失败要能定位**——每个 TEST_CASE 名带模块前缀（reflection/、scene/…），
#      ctest 输出直接可读。
#   3. **不引入第二套构建**——测试是根工程的普通子目录，`-DBUILD_TESTS=ON` 即可，
#      与 CI 现有四平台编译共用一切依赖与工具链。
# ============================================================================

include(cmake/DoctestSetup.cmake)

add_executable(ShitEngineTests
    main.cpp
    # ── 反射层 ──
    test_field_kind.cpp
    test_field_codec.cpp
    test_container.cpp
    test_inspector_contract.cpp
    test_reflection.cpp
    test_type_identity.cpp
    # ── 序列化 ──
    test_serialization.cpp
    # ── 场景/对象模型 ──
    test_scene.cpp
    # 「每类型一组件」已拍板约束（2026-12-26）
    test_component_uniqueness.cpp
    # ── 固定步时序 ──
    test_fixed_step.cpp
    # ── 资源路径 ──
    test_resource_path.cpp
    # ── C ABI（阶段 2.4）──
    test_capi.cpp
    capi_smoke.c
    # ── 托管脚本身份（阶段 3.2；不依赖 .NET，四平台可跑）──
    test_managed_identity.cpp
    test_managed_scene_roundtrip.cpp
)

# capi_smoke.c 必须由 **C 编译器**编译，不能跟着 C++ 走。
#
# 为什么这条设置是整个 Phase 2 的验收核心：`ShitApi.h` 的唯一承诺是
# 「纯 C 编译器能直接用」。若 capi_smoke.c 被当成 C++ 编，那么头文件里混进
# `namespace`、`std::string`、`bool`、`enum class`、默认参数之类的东西
# 照样能通过——测试就变成了自欺欺人。
#
# 注意同时显式指定 C 标准：不指定时各编译器的默认标准随版本变化，
# 而 `_Static_assert` 需要 C11。用 if/else 而不是两次 set_source_files_properties
# 覆盖——后者能工作，但依赖"后一次调用覆盖前一次"这个隐含语义，
# 以后有人在中间插一行就会静默变成"给 GCC 传 /std:c11"。
set_source_files_properties(capi_smoke.c PROPERTIES LANGUAGE C)
if(MSVC)
    # /TC 由 CMake 按 LANGUAGE C 自动带上；这里只需 C 标准。
    # VS2019 16.7+ 支持 /std:c11。更早的版本不认识这个开关，
    # 但 `_Static_assert` 在它们的默认 C 模式下也可用，故可省。
    set_source_files_properties(capi_smoke.c PROPERTIES COMPILE_OPTIONS "/std:c11")
else()
    set_source_files_properties(capi_smoke.c PROPERTIES COMPILE_OPTIONS "-std=c11")
endif()

target_link_libraries(ShitEngineTests PRIVATE ShitEngine doctest::doctest)

set_target_properties(ShitEngineTests PROPERTIES CXX_STANDARD 20)

# MSVC 中文注释 / spdlog 需要 UTF-8（引擎已 PUBLIC 带 /utf-8，此处仅兜底）
if(MSVC)
    target_compile_options(ShitEngineTests PRIVATE /utf-8)
endif()

# 测试可执行与引擎 DLL 同目录：Windows 上避免 PATH 依赖
set_target_properties(ShitEngineTests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_test(NAME ShitEngineTests COMMAND ShitEngineTests)
set_tests_properties(ShitEngineTests PROPERTIES
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    TIMEOUT 120)

# ── C# 脚本宿主引导冒烟测试（阶段 3.1）──
#
# 独立可执行而不是塞进 ShitEngineTests：它要**真的启动 CoreCLR**，
# 那会往进程里塞一整套 .NET 运行时状态。混进主测试套件会让"引擎单元测试"
# 多一个 .NET 依赖，而主套件的价值恰恰在于它能在任何 headless 环境跑。
#
# 允许 SKIP（ctest 返回码 77）：没有 .NET 运行时的机器上宿主起不来是
# **设计好的降级路径**，不是缺陷。CI 的部分平台（Linux/macOS 的某些 job）
# 没装 .NET —— 把它们判红只会训练人忽略红色。
if(TARGET ShitScriptHost)
    add_executable(ShitScriptHostSmoke scripthost_smoke.c)
    target_include_directories(ShitScriptHostSmoke PRIVATE
        "${CMAKE_SOURCE_DIR}/Engine/include")
    target_link_libraries(ShitScriptHostSmoke PRIVATE ${CMAKE_DL_LIBS})
    set_source_files_properties(scripthost_smoke.c PROPERTIES LANGUAGE C)
    if(MSVC)
        set_source_files_properties(scripthost_smoke.c PROPERTIES COMPILE_OPTIONS "/std:c11")
    else()
        set_source_files_properties(scripthost_smoke.c PROPERTIES COMPILE_OPTIONS "-std=c11")
    endif()
    set_target_properties(ShitScriptHostSmoke PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_test(NAME ShitScriptHostSmoke COMMAND ShitScriptHostSmoke)
    set_tests_properties(ShitScriptHostSmoke PROPERTIES
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        TIMEOUT 120
        SKIP_RETURN_CODE 77)

    # ── C# 脚本端到端验证（Phase 3.1 + 3.2 验收核心）──
    #
    # 与上面的引导冒烟测试分开：那个只验证"CLR 能起来"，这个验证
    # "类型扫描 → 实例创建 → 钩子派发 → 字段读写"整条链路。
    # 后者需要示例脚本程序集，而那是另一份构建产物（dotnet build），
    # 因此单独一个可执行 + 单独一个 ctest 用例，失败时能一眼区分是哪一层。
    add_executable(ShitScriptHostE2E scripthost_e2e.c)
    target_include_directories(ShitScriptHostE2E PRIVATE
        "${CMAKE_SOURCE_DIR}/Engine/include")
    target_link_libraries(ShitScriptHostE2E PRIVATE ${CMAKE_DL_LIBS})
    set_source_files_properties(scripthost_e2e.c PROPERTIES LANGUAGE C)
    if(MSVC)
        set_source_files_properties(scripthost_e2e.c PROPERTIES COMPILE_OPTIONS "/std:c11")
    else()
        set_source_files_properties(scripthost_e2e.c PROPERTIES COMPILE_OPTIONS "-std=c11")
    endif()
    set_target_properties(ShitScriptHostE2E PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_dependencies(ShitScriptHostE2E ShitScriptHost)

    # 示例脚本程序集：构建并拷到 bin/（端到端测试的输入）
    # 与 Scripting/src/ShitScriptHost.Native/CMakeLists.txt 同样的理由：
    # 用显式 `-o` 指定输出目录，不猜 `bin/<Config>/net10.0`
    # （SDK 会按 RID 决定子目录，且增量构建可能不写任何文件）。
    set(_SAMPLE_PROJ "${CMAKE_SOURCE_DIR}/Scripting/samples/SampleScripts/SampleScripts.csproj")
    if(EXISTS "${_SAMPLE_PROJ}")
        set(_SAMPLE_ARTIFACTS "${CMAKE_CURRENT_BINARY_DIR}/sample-scripts-out")
        file(MAKE_DIRECTORY "${_SAMPLE_ARTIFACTS}")
        add_custom_command(TARGET ShitScriptHostE2E POST_BUILD
            COMMAND "${DOTNET_EXECUTABLE}" build "${_SAMPLE_PROJ}"
                    -c $<IF:$<CONFIG:Debug>,Debug,Release>
                    --nologo -v quiet
                    -o "${_SAMPLE_ARTIFACTS}"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                    "${_SAMPLE_ARTIFACTS}"
                    "${CMAKE_BINARY_DIR}/bin"
            COMMENT "构建示例脚本程序集（端到端测试用）"
        )
    endif()

    add_test(NAME ShitScriptHostE2E COMMAND ShitScriptHostE2E)
    set_tests_properties(ShitScriptHostE2E PROPERTIES
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        TIMEOUT 120
        SKIP_RETURN_CODE 77)

    # ── 引擎侧 ScriptBridge 端到端冒烟（真宿主 + 真 CLR + 进程内同一份 ShitEngine.dll）──
    #
    # 与上面两个 C 测试的分工：`scripthost_smoke/e2e` 直接调宿主函数表（绕开引擎）；
    # 本目标走 Editor / Runtime 用的同一个入口 `ScriptBridge::Load`，在真实引擎进程里
    # 验证「托管类型注册 → 反射基类链 → .scene 反序列化托管组件 → 字段重放 → OnStart
    # 派发 → FieldInfo 读写 → 每类型一组件 → 热重载保留字段值 → 有序卸载」。
    # 上一轮 Editor 真机 E2E 的引擎侧链路由此变成可重复的自动冒烟（不再只靠手点）。
    # 没有宿主/程序集/运行时 → 返回 77（SKIP），与两个 C 测试同一约定。
    add_executable(ShitScriptBridgeE2E scriptbridge_e2e.cpp)
    target_link_libraries(ShitScriptBridgeE2E PRIVATE ShitEngine)
    set_target_properties(ShitScriptBridgeE2E PROPERTIES
        CXX_STANDARD 20
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    if(MSVC)
        target_compile_options(ShitScriptBridgeE2E PRIVATE /utf-8)
    endif()
    # 示例脚本程序集由 ShitScriptHostE2E 的 POST_BUILD 构建并拷进 bin/，保证先于本测试运行
    add_dependencies(ShitScriptBridgeE2E ShitScriptHostE2E)
    add_test(NAME ShitScriptBridgeE2E COMMAND ShitScriptBridgeE2E)
    set_tests_properties(ShitScriptBridgeE2E PROPERTIES
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        TIMEOUT 180
        SKIP_RETURN_CODE 77)
endif()
