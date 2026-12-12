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
)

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
