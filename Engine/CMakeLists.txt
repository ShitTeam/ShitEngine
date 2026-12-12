# Engine 库目标
# 根 CMakeLists.txt 通过 add_subdirectory(Engine) 引入本文件

# ── 依赖 ──
option(BUILD_SHARED_LIBS "依赖库默认编译为动态库" ON)
include(cmake/DependencyManager.cmake)
setup_project_dependencies()

# Doxygen API 文档 (cmake --build . --target docs)
include(cmake/Docs.cmake)

# GLM
add_definitions(-DGLM_FORCE_RADIANS)
add_definitions(-DGLM_FORCE_DEPTH_ZERO_TO_ONE)

# ── 库目标 ──────────────────────────────────────────────
add_library(ShitEngine SHARED
    # Core
    "src/ShitEngine/Core/Game.cpp"
    "src/ShitEngine/Core/Log.cpp"
    "src/ShitEngine/Core/Time.cpp"
    "src/ShitEngine/Core/Window.cpp"
    "src/ShitEngine/Core/Config.cpp"
    "src/ShitEngine/Core/TextInputGate.cpp"
    "src/ShitEngine/Core/EngineContext.cpp"
    "src/ShitEngine/Event/EventBus.cpp"
    # Math
    "src/ShitEngine/Math.cpp"
    # Audio
    "src/ShitEngine/Audio/AudioTrack.cpp"
    "src/ShitEngine/Audio/AudioPlayer.cpp"
    "src/ShitEngine/Audio/AudioSource.cpp"
    # Input
    "src/ShitEngine/Input/Input.cpp"
    # Scene
    "src/ShitEngine/Scene/Scene.cpp"
    "src/ShitEngine/Scene/SceneManager.cpp"
    "src/ShitEngine/Scene/SceneSerializer.cpp"
    "src/ShitEngine/Scene/SceneSerializerVersion.cpp"
    "src/ShitEngine/Scene/FixedStepAccumulator.cpp"
    # GameObject
    "src/ShitEngine/GameObject/GameObject.cpp"
    "src/ShitEngine/GameObject/ComponentRef.cpp"
    "src/ShitEngine/GameObject/Prefab.cpp"
    # Plugin
    "src/ShitEngine/Plugin/PluginManager.cpp"
    # Component
    "src/ShitEngine/Component/Component.cpp"
    "src/ShitEngine/Component/Behavior.cpp"
    "src/ShitEngine/Component/TransformComponent.cpp"
    "src/ShitEngine/Component/RendererComponent.cpp"
    "src/ShitEngine/Component/SpriteRenderer.cpp"
    "src/ShitEngine/Component/CameraComponent.cpp"
    "src/ShitEngine/Component/AnimationComponent.cpp"
    "src/ShitEngine/Component/Tilemap.cpp"
    # Animation
    "src/ShitEngine/Animation/AnimationClip.cpp"
    "src/ShitEngine/Animation/Animator.cpp"
    # Render
    "src/ShitEngine/Render/RenderSystem.cpp"
    "src/ShitEngine/Render/Renderer.cpp"
    "src/ShitEngine/Render/Sprite.cpp"
    "src/ShitEngine/Render/Animation.cpp"
    "src/ShitEngine/Render/SpriteSheet.cpp"
    # Resource
    "src/ShitEngine/Resource/ResourceManager.cpp"
    "src/ShitEngine/Resource/Resource.cpp"
    # System
    "src/ShitEngine/System/System.cpp"
    "src/ShitEngine/System/BehaviorSystem.cpp"
    # Reflection
    "src/ShitEngine/Reflection/TypeRegistry.cpp"
    "src/ShitEngine/Reflection/FieldKind.cpp"
    "src/ShitEngine/Reflection/FieldCodec.cpp"
    # CApi（稳定 C ABI —— 阶段 2.1/2.2/2.3；C# 侧 P/Invoke 的全部内容）
    "src/ShitEngine/CApi/ShitApi.cpp"
    "src/ShitEngine/CApi/ShitApiHandles.cpp"
    # Scripting（托管宿主接入 —— 阶段 3.1/3.2/3.5；不含任何 .NET 依赖）
    "src/ShitEngine/Scripting/ScriptBridge.cpp"
    "src/ShitEngine/Scripting/ManagedComponent.cpp"
    # UI
    "src/ShitEngine/UI/UITransform.cpp"
    "src/ShitEngine/UI/UIRendererComponent.cpp"
    "src/ShitEngine/UI/UICanvas.cpp"
    "src/ShitEngine/UI/UIImage.cpp"
    "src/ShitEngine/UI/UIText.cpp"
    "src/ShitEngine/UI/UIButton.cpp"
    "src/ShitEngine/UI/UIRenderSystem.cpp"
    "src/ShitEngine/UI/UITextInput.cpp"
    "src/ShitEngine/UI/UITextBox.cpp"
    "src/ShitEngine/UI/UITextArea.cpp"
    # Physics
    "src/ShitEngine/Physics/PhysicsSystem2D.cpp"
    "src/ShitEngine/Physics/RigidBody2D.cpp"
    "src/ShitEngine/Physics/Joint2D.cpp"
    "src/ShitEngine/Physics/BoxCollider2D.cpp"
    "src/ShitEngine/Physics/CircleCollider2D.cpp"
)

# 引擎 DLL 所有配置统一命名 ShitEngine.dll：Debug 不加 -d、MinGW 不加 lib 前缀。
# 插件 DLL 按模块名静态导入引擎，加载器仅当进程内已加载模块与导入名完全一致时才复用；
# 命名漂移（ShitEngine-d.dll / libShitEngine.dll）会让插件 LoadLibrary 报 126
# （找不到模块），甚至重复加载第二份引擎导致静态状态分裂。
set_target_properties(ShitEngine PROPERTIES
    OUTPUT_NAME "ShitEngine"
    PREFIX      ""
)

target_include_directories(ShitEngine PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

# 生成代码只有 Engine 内部 (Game.cpp) 需要，不对消费者暴露
# 避免 Plugin 编译时 Engine/generated 和 Plugin/generated 的 ReflectionRegisterAll.h 冲突
target_include_directories(ShitEngine PRIVATE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/generated>)

target_precompile_headers(ShitEngine PRIVATE "include/ShitEngine/Core/pch.h")
target_compile_definitions(ShitEngine PRIVATE SHIT_EXPORTS)

target_link_libraries(ShitEngine PUBLIC
    SDL3::SDL3
    SDL3_mixer::SDL3_mixer
    SDL3_image::SDL3_image
    SDL3_ttf::SDL3_ttf
    spdlog::spdlog
    glm::glm
    nlohmann_json::nlohmann_json
    box2d::box2d)

set_target_properties(ShitEngine PROPERTIES CXX_STANDARD 20)

# ── 反射扫描（须在依赖配置后，以传入 glm/SDL3 等 include 路径，否则
# 反射头里的 Vector2=glm::vec2、SDL_FRect 等类型会解析失败）──
if(BUILD_TOOLS)
    FetchContent_GetProperties(glm)
    FetchContent_GetProperties(SDL3)
    FetchContent_GetProperties(nlohmann_json)
    set(_ENGINE_REFLECT_INCS "")
    if(glm_SOURCE_DIR)
        list(APPEND _ENGINE_REFLECT_INCS "${glm_SOURCE_DIR}")
    endif()
    if(SDL3_SOURCE_DIR)
        list(APPEND _ENGINE_REFLECT_INCS "${SDL3_SOURCE_DIR}/include")
    endif()
    # nlohmann/json：反射头里只有 AnimationClip.h 直接 #include <nlohmann/json.hpp>
    # （toJson/fromJson 的签名要它）。**缺少这条路径的后果是静默的**：
    # libclang 解析失败后该文件被计入"含反射标记"却不产出任何类型，
    # 既没有 error 也没有 gen 输出——扫描器只打印总的 "Scanned N files"。
    if(nlohmann_json_SOURCE_DIR)
        list(APPEND _ENGINE_REFLECT_INCS "${nlohmann_json_SOURCE_DIR}/include")
    endif()
    setup_reflection_scan(engine
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ShitEngine"
        "${CMAKE_CURRENT_SOURCE_DIR}/generated/reflection"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        ${_ENGINE_REFLECT_INCS}
    )
endif()

# MSVC 使用者也需要 /utf-8（spdlog 要求）
if(MSVC)
    target_compile_options(ShitEngine PUBLIC /utf-8)
endif()

# ── Install ──────────────────────────────────────────────
include(GNUInstallDirs)

# 头文件
install(DIRECTORY include/ShitEngine
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        FILES_MATCHING PATTERN "*.h"
        PATTERN "pch.h" EXCLUDE)
install(FILES include/ShitEngine.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

# 安装第三方依赖头文件
#   优先取 FetchContent 源码路径；若本地已装系统包（find_package 命中），
#   则改从包的 include 目录拷贝，保证 SDK 头文件自包含。
macro(_install_fetch_headers _dep _pkg _subdir _pattern)
    FetchContent_GetProperties(${_dep})
    set(_dir "${${_dep}_SOURCE_DIR}")
    if(_dir AND EXISTS "${_dir}/${_subdir}")
        install(DIRECTORY "${_dir}/${_subdir}"
                DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
                FILES_MATCHING PATTERN "${_pattern}")
    elseif(DEFINED ${_pkg}_INCLUDE_DIR AND EXISTS "${${_pkg}_INCLUDE_DIR}")
        install(DIRECTORY "${${_pkg}_INCLUDE_DIR}"
                DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
                FILES_MATCHING PATTERN "${_pattern}")
    endif()
endmacro()

_install_fetch_headers(spdlog       spdlog        "include/spdlog"      "*.h")
_install_fetch_headers(SDL3         SDL3          "include/SDL3"        "*.h")
_install_fetch_headers(SDL3_mixer   SDL3_mixer    "include/SDL3_mixer"  "*.h")
_install_fetch_headers(SDL3_image   SDL3_image    "include/SDL3_image"  "*.h")
_install_fetch_headers(SDL3_ttf     SDL3_ttf      "include/SDL3_ttf"    "*.h")
_install_fetch_headers(glm          glm           "glm"                 "*.*")
_install_fetch_headers(json         nlohmann_json "include/nlohmann"    "*.hpp")

# 库文件（所有配置统一 ShitEngine.dll，无 -d 后缀——见上方 set_target_properties 的插件 ABI 说明）
install(TARGETS ShitEngine
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})

# 第三方依赖运行时库收集 → SDK bin/
# 在 install 阶段动态 GLOB 构建产物，避免 configure 时机陷阱（configure 时产物尚不存在）。
# 各平台输出位置：
#   Windows: DLL → ${CMAKE_BINARY_DIR}/bin（RUNTIME_OUTPUT_DIRECTORY）
#   Unix:    .so/.dylib → ${CMAKE_BINARY_DIR}/lib（LIBRARY_OUTPUT_DIRECTORY）
#           部分 vendored 库（如 SDL3_mixer 的 wavpack/mpg123）输出到 _deps 子目录
if(WIN32)
    install(CODE "
        # 清理目标目录中陈旧的引擎 DLL 变体：旧命名 libShitEngine.dll / ShitEngine-d.dll
        # 会随历次 install 残留（install 只增不删），SDK 消费者可能静默链到旧引擎
        file(GLOB _STALE_ENGINE
             \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/ShitEngine*\"
             \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/libShitEngine*\")
        foreach(_s IN LISTS _STALE_ENGINE)
            file(REMOVE \"\${_s}\")
        endforeach()
        file(GLOB _SDK_DLLS \"${CMAKE_BINARY_DIR}/bin/*.dll\")
        foreach(_f IN LISTS _SDK_DLLS)
            file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\"
                 TYPE FILE FILES \"\${_f}\")
        endforeach()
    ")
elseif(APPLE)
    install(CODE "
        file(GLOB _STALE_ENGINE
             \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/libShitEngine*\"
             \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/ShitEngine*\")
        foreach(_s IN LISTS _STALE_ENGINE)
            file(REMOVE \"\${_s}\")
        endforeach()
        file(GLOB_RECURSE _SDK_LIBS
            \"${CMAKE_BINARY_DIR}/lib/*.dylib\"
            \"${CMAKE_BINARY_DIR}/_deps/*/lib/*.dylib\")
        foreach(_f IN LISTS _SDK_LIBS)
            file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\"
                 TYPE FILE FILES \"\${_f}\")
        endforeach()
    ")
else()
    install(CODE "
        file(GLOB _STALE_ENGINE
             \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/libShitEngine*\"
             \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/ShitEngine*\")
        foreach(_s IN LISTS _STALE_ENGINE)
            file(REMOVE \"\${_s}\")
        endforeach()
        file(GLOB_RECURSE _SDK_LIBS
            \"${CMAKE_BINARY_DIR}/lib/*.so*\"
            \"${CMAKE_BINARY_DIR}/_deps/*/lib/*.so*\")
        foreach(_f IN LISTS _SDK_LIBS)
            file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\"
                 TYPE FILE FILES \"\${_f}\")
        endforeach()
    ")
endif()

# CMake config
include(CMakePackageConfigHelpers)
configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ShitEngineConfig.cmake.in
    ${CMAKE_BINARY_DIR}/ShitEngineConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ShitEngine
    PATH_VARS CMAKE_INSTALL_INCLUDEDIR CMAKE_INSTALL_LIBDIR)

write_basic_package_version_file(
    ${CMAKE_BINARY_DIR}/ShitEngineConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)

install(FILES
    ${CMAKE_BINARY_DIR}/ShitEngineConfig.cmake
    ${CMAKE_BINARY_DIR}/ShitEngineConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ShitEngine)

# CPack
set(CPACK_PACKAGE_NAME ShitEngine)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Lightweight 2D game engine based on C++20 and SDL3")
include(CPack)

# 当 BUILD_TOOLS=ON 时，自动运行 Scanner 生成反射代码
if(BUILD_TOOLS AND TARGET reflect-engine)
    add_dependencies(ShitEngine reflect-engine)
    message(STATUS "ReflectionScanner integration enabled (engine) — auto-generating .gen.h files")
endif()
