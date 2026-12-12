#pragma once

/**
 * @file ShitEngine.h
 * @brief 消费者统一入口——include 本文件即获得引擎全部公共头（Core/场景/对象/
 *        组件/渲染/动画/音频/输入/事件/资源/反射/UI/物理/插件）。
 */
// Core
#include "ShitEngine/Core/Core.h"
#include "ShitEngine/Core/EngineContext.h"
#include "ShitEngine/Core/Game.h"
#include "ShitEngine/Core/Log.h"
#include "ShitEngine/Core/Time.h"
#include "ShitEngine/Core/Window.h"
#include "ShitEngine/Core/Config.h"
#include "ShitEngine/Core/TextInputGate.h"

// Event
#include "ShitEngine/Event/Event.h"
#include "ShitEngine/Event/EventBus.h"

// Audio
#include "ShitEngine/Audio/AudioPlayer.h"
#include "ShitEngine/Audio/AudioSource.h"

// Math
#include "ShitEngine/Math.h"

// Input
#include "ShitEngine/Input/Input.h"

// Scene
#include "ShitEngine/Scene/Scene.h"
#include "ShitEngine/Scene/SceneManager.h"
#include "ShitEngine/Scene/SceneSerializer.h"
#include "ShitEngine/Scene/FixedStepAccumulator.h"

// System（Scene::registerSystem<T>() 的 T 需完整定义，故随统一入口暴露）
#include "ShitEngine/System/System.h"
#include "ShitEngine/System/BehaviorSystem.h"

// GameObject
#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/GameObject/ComponentRef.h"
#include "ShitEngine/GameObject/Prefab.h"

// Plugin（Runtime 与编辑器共享的动态插件加载）
#include "ShitEngine/Plugin/PluginManager.h"

// Scripting（C# 脚本宿主接入点，Phase 3）
//
// **为什么把 ScriptBridge 放进统一入口**：Runtime 与编辑器都需要"按 config.json
// 决定要不要加载托管脚本"，而它们都只 include `<ShitEngine.h>`（消费者约定）。
// 若只在需要的地方单独 include 深层路径，等于给消费者新增一条"你得知道引擎内部
// 目录结构"的隐式规则。`ScriptBridge.h` 本身不 include 任何托管头、不链接 hostfxr
// （只 include 纯 C 的 `ShitScriptHostApi.h`），所以放进统一入口**不会**让
// "没有 .NET 的机器"多任何编译期依赖 —— 这正是它当初被设计成这样的原因。
#include "ShitEngine/Scripting/ScriptBridge.h"

// Component
#include "ShitEngine/Component/Component.h"
#include "ShitEngine/Component/Behavior.h"
#include "ShitEngine/Component/TransformComponent.h"
#include "ShitEngine/Component/RendererComponent.h"
#include "ShitEngine/Component/SpriteRenderer.h"
#include "ShitEngine/Component/CameraComponent.h"
#include "ShitEngine/Component/AnimationComponent.h"
#include "ShitEngine/Component/Tilemap.h"

// Render
#include "ShitEngine/Render/RenderSystem.h"
#include "ShitEngine/Animation/AnimationClip.h"
#include "ShitEngine/Animation/Animator.h"
#include "ShitEngine/Render/Renderer.h"
#include "ShitEngine/Render/Sprite.h"
#include "ShitEngine/Render/Animation.h"
#include "ShitEngine/Render/SpriteSheet.h"

// Resource
#include "ShitEngine/Resource/ResourceManager.h"

// Reflection
#include "ShitEngine/Reflection/FieldKind.h"
#include "ShitEngine/Reflection/TypeInfo.h"
#include "ShitEngine/Reflection/TypeRegistry.h"
#include "ShitEngine/Reflection/Macros.h"
#include "ShitEngine/Reflection/EngineTypes.h"
#include "ShitEngine/Reflection/FieldCodec.h"

// UI
#include "ShitEngine/UI/UITransform.h"
#include "ShitEngine/UI/UIRendererComponent.h"
#include "ShitEngine/UI/UICanvas.h"
#include "ShitEngine/UI/UIImage.h"
#include "ShitEngine/UI/UIText.h"
#include "ShitEngine/UI/UIButton.h"
#include "ShitEngine/UI/UIRenderSystem.h"
#include "ShitEngine/UI/UITextInput.h"
#include "ShitEngine/UI/UITextBox.h"
#include "ShitEngine/UI/UITextArea.h"

// Physics
#include "ShitEngine/Physics/PhysicsSystem2D.h"
#include "ShitEngine/Physics/RigidBody2D.h"
#include "ShitEngine/Physics/Joint2D.h"
#include "ShitEngine/Physics/BoxCollider2D.h"
#include "ShitEngine/Physics/CircleCollider2D.h"
