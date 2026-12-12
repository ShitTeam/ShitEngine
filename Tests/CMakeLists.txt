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
    # ── 固定步时序 ──
    test_fixed_step.cpp
    # ── 资源路径 ──
    test_resource_path.cpp
    # ── C ABI（阶段 2.4）──
    test_capi.cpp
    capi_smoke.c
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
