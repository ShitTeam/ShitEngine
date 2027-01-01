#include "ShitEngine/Core/pch.h"

#include "ShitEngine/CApi/ShitApi.h"
#include "ShitApiHandles.h"

#include "ShitEngine/Core/Log.h"
#include "ShitEngine/Core/Time.h"
#include "ShitEngine/Input/Input.h"
#include "ShitEngine/Scene/Scene.h"
#include "ShitEngine/Scene/SceneManager.h"
#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/Component/Component.h"
#include "ShitEngine/Component/TransformComponent.h"
#include "ShitEngine/Component/RendererComponent.h"
#include "ShitEngine/Component/SpriteRenderer.h"
#include "ShitEngine/Audio/AudioSource.h"
#include "ShitEngine/Component/CameraComponent.h"
#include "ShitEngine/Component/AnimationComponent.h"
#include "ShitEngine/Animation/Animator.h"
#include "ShitEngine/GameObject/Prefab.h"
#include "ShitEngine/Physics/RigidBody2D.h"
#include "ShitEngine/Reflection/FieldCodec.h"
#include "ShitEngine/Resource/ResourceManager.h"
#include "ShitEngine/Reflection/TypeRegistry.h"
#include "ShitEngine/Reflection/EngineTypes.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

/* ══════════════════════════════════════════════════════════════════════════
 * C ABI 实现层
 *
 * 分工：
 *   `ShitApiHandles.{h,cpp}` —— 句柄 <-> 指针、字符串输出两趟协议。
 *   本文件                    —— 每个 C 函数的"最后一公里"：解析句柄、
 *                                按需类型校验、把结果翻译成纯值。
 *
 * 实现约定（每个函数都必须满足，缺一条就是跨语言崩溃点）：
 *   1. 不抛异常。引擎内可能抛的地方（`std::string` 分配、JSON 解析）在这里
 *      都不在关键路径上；容器/日志调用本身不抛。**绝不**让异常穿过
 *      `extern "C"` 边界——那等于进程崩溃，且崩溃点在调用方，栈上看不出
 *      是引擎干的。
 *   2. 不 abort。脚本里的笔误不该让整个游戏进程消失。
 *   3. 失效句柄一律静默降级（查询给中性值、写入 no-op）。
 *   4. **类型不符时写入返回 no-op 并打 WARN**——静默失败是脚本调试里最
 *      耗时的一类问题（"我明明设了速度，为什么没动"）。但查询方向刻意
 *      保持安静：脚本里对组件做能力探测（"有没有刚体？"）是正常写法，
 *      每次探测都刷 WARN 会把日志淹掉。
 * ══════════════════════════════════════════════════════════════════════════ */

namespace Shit {
	namespace CApi {

		namespace {

			/// @brief C 的 int32 布尔 → `ShitBool`（集中在一处，避免各处写成 `v ? 1 : 0`
			/// 之类不易察觉的截断）
			inline ShitBool ToShitBool(bool value) {
				return value ? SHIT_TRUE : SHIT_FALSE;
			}

			/// @brief 写入方向遇到类型不符时的提示（查询方向刻意不调用它，见文件头约定 4）
			void WarnTypeMismatch(const char* function, const char* expected) {
				ST_CORE_WARN("[CApi] {}：目标组件不是 {}（或已失效），操作已忽略", function, expected);
			}

			inline std::string SafeString(const char* text) {
				return text ? std::string(text) : std::string();
			}

		} // namespace

		// ══════════════════════════════════════════════════════════════════
		// 日志
		// ══════════════════════════════════════════════════════════════════

		void LogWrite(int32_t level, const char* utf8Message) {
			// 走 client logger（`ST_*` 宏 = "App"），不是 core logger：
			// 脚本日志属于用户代码，编辑器日志面板按来源分色，混进 core 会
			// 让"引擎报错"与"脚本打印"分不开。
			//
			// 宏本身空指针安全（`Log::Init` 之前调用静默跳过），所以这里
			// 不需要额外判空——这一点很重要：纯 C 宿主可能不调 Log::Init，
			// 那也必须能正常跑。
			const char* message = utf8Message ? utf8Message : "";

			// 用 "%s" 一样安全的做法是 fmt 的 "{}"：把消息当**参数**而不是
			// 格式串。若直接 ST_INFO(message) 而消息里含 `{}`，spdlog 会把它
			// 当占位符解析 → 运行期抛 fmt 异常 → 穿过 extern "C" → 崩溃。
			// 这是本函数唯一真正危险的地方（脚本日志内容完全不可控）。
			switch (level) {
			case SHIT_LOG_LEVEL_TRACE:    ST_TRACE("{}", message); break;
			case SHIT_LOG_LEVEL_DEBUG:    ST_DEBUG("{}", message); break;
			case SHIT_LOG_LEVEL_INFO:     ST_INFO("{}", message); break;
			case SHIT_LOG_LEVEL_WARN:     ST_WARN("{}", message); break;
			case SHIT_LOG_LEVEL_ERROR:    ST_ERROR("{}", message); break;
			case SHIT_LOG_LEVEL_CRITICAL: ST_CRITICAL("{}", message); break;
			default:
				// 越界等级按 INFO 处理（契约见头文件）。不报错：等级是调用方
				// 传的枚举值，为它拒绝整条日志只会丢掉有用的信息。
				ST_INFO("{}", message);
				break;
			}
		}

		// ══════════════════════════════════════════════════════════════════
		// 时间
		// ══════════════════════════════════════════════════════════════════

		float TimeGetDeltaTime() { return Time::GetDeltaTime(); }
		double TimeGetTotalTime() { return Time::GetTotalTime(); }

		int32_t TimeGetTargetFps() {
			// `Time::GetTargetFPS()` 返回 `unsigned int`；这里转 int32 是刻意的
			// 契约收窄：0 = 不限，实际取值不可能超过 INT32_MAX（那意味着
			// 每帧等待时间为 0）。收窄让托管侧直接用 `int`，不用碰 uint。
			return static_cast<int32_t>(Time::GetTargetFPS());
		}

		void TimeSetTargetFps(int32_t fps) {
			// 负值钳到 0（= 不限），不让它变成 `unsigned` 的巨大值。
			// 若直接 static_cast<unsigned>(-1) = 4294967295，帧率控制里
			// `1e9 / fps` 会得到 0 → 每帧零等待但也不算错，可读性上却是灾难。
			Time::SetTargetFPS(static_cast<unsigned>(fps > 0 ? fps : 0));
		}

		// ══════════════════════════════════════════════════════════════════
		// 输入
		// ══════════════════════════════════════════════════════════════════

		ShitBool InputIsKeyDown(int32_t keyCode) {
			return ToShitBool(Input::IsKeyDown(static_cast<KeyCode>(keyCode)));
		}
		ShitBool InputIsKeyPressed(int32_t keyCode) {
			return ToShitBool(Input::IsKeyPressed(static_cast<KeyCode>(keyCode)));
		}
		ShitBool InputIsKeyReleased(int32_t keyCode) {
			return ToShitBool(Input::IsKeyReleased(static_cast<KeyCode>(keyCode)));
		}

		ShitBool InputIsMouseButtonDown(int32_t mouseButton) {
			return ToShitBool(Input::IsMouseButtonDown(static_cast<MouseButton>(mouseButton)));
		}
		ShitBool InputIsMouseButtonPressed(int32_t mouseButton) {
			return ToShitBool(Input::IsMouseButtonPressed(static_cast<MouseButton>(mouseButton)));
		}
		ShitBool InputIsMouseButtonReleased(int32_t mouseButton) {
			return ToShitBool(Input::IsMouseButtonReleased(static_cast<MouseButton>(mouseButton)));
		}

		ShitVector2 InputGetMousePosition() {
			const Vector2 p = Input::GetMousePosition();
			return ShitVector2{ p.x, p.y };
		}

		ShitVector2 InputGetMouseScroll() {
			const Vector2 s = Input::GetMouseScroll();
			return ShitVector2{ s.x, s.y };
		}

		// 动作/轴名未配置时引擎侧本来就返回 false / 0（`m_mappingsReady` 未编译
		// 时查不到绑定），所以这里不需要额外校验——把"名字拼错"和"没按"统一
		// 成 false 是可接受的语义（Unity 的虚拟轴也是这个行为）。
		ShitBool InputIsActionDown(const char* action) {
			return ToShitBool(!action ? false : Input::IsActionDown(SafeString(action)));
		}
		ShitBool InputIsActionPressed(const char* action) {
			return ToShitBool(!action ? false : Input::IsActionPressed(SafeString(action)));
		}
		ShitBool InputIsActionReleased(const char* action) {
			return ToShitBool(!action ? false : Input::IsActionReleased(SafeString(action)));
		}
		float InputGetAxis(const char* axis) {
			return axis ? Input::GetAxis(SafeString(axis)) : 0.0f;
		}

		// ══════════════════════════════════════════════════════════════════
		// 场景
		// ══════════════════════════════════════════════════════════════════

		int32_t SceneGetName(char* buffer, uint32_t capacity) {
			Scene* scene = CurrentScene();
			if (!scene) return CopyString("", buffer, capacity);
			return CopyString(scene->getName(), buffer, capacity);
		}

		uint64_t SceneGetGeneration() {
			Scene* scene = CurrentScene();
			return scene ? scene->getGeneration() : 0;
		}

		int32_t SceneGetGameObjects(ShitGameObject* buffer, uint32_t capacity) {
			Scene* scene = CurrentScene();
			if (!scene) return 0;

			std::vector<GameObject*> objects = scene->collectGameObjects();

			// 按句柄升序 = 创建顺序。为什么排序：
			//   1. 容器顺序虽然是创建顺序，但 `collectGameObjects` 是快照、不承诺
			//      与句柄顺序一致——句柄才是单调分配、永不复用的创建序；
			//   2. 句柄是单调分配的，排序后顺序**稳定且可预测**，调用方可以
			//      据此做"上一帧的第 i 个 vs 这一帧的第 i 个"这类增量比较。
			// 代价是一次 n log n 排序，n 是对象数（千级），可接受。
			std::sort(objects.begin(), objects.end(),
				[](const GameObject* a, const GameObject* b) { return a->getUuid() < b->getUuid(); });

			const int32_t total = static_cast<int32_t>(objects.size());
			if (!buffer || capacity == 0) return total;

			const size_t count = (std::min)(objects.size(), static_cast<size_t>(capacity));
			for (size_t i = 0; i < count; ++i) {
				buffer[i] = objects[i]->getUuid();
			}
			return total;
		}

		ShitGameObject SceneFindGameObject(const char* name) {
			Scene* scene = CurrentScene();
			if (!scene || !name) return SHIT_INVALID_HANDLE;
			return HandleOf(scene->findGameObjectByName(SafeString(name)));
		}

		ShitGameObject SceneCreateGameObject(const char* name) {
			Scene* scene = CurrentScene();
			if (!scene) return SHIT_INVALID_HANDLE;
			// 创建即属于场景（立即入容器并触发 onAttach），返回值立刻可用——
			// 句柄解析按容器现查，调用方拿到句柄当帧就能读写、挂父级。
			return HandleOf(scene->createGameObject(SafeString(name)));
		}

		ShitBool SceneLoadFromFile(const char* utf8Path) {
			if (!utf8Path) return SHIT_FALSE;
			// 失败时当前场景保持不变（`SceneManager` 已保证：解析/实例化失败
			// 不触碰当前场景），因此调用方拿到 false 后可以继续用旧场景。
			return ToShitBool(SceneManager::LoadSceneFromFile(SafeString(utf8Path)));
		}

		ShitGameObject SceneInstantiatePrefab(const char* utf8Path, const char* utf8Name) {
			Scene* scene = CurrentScene();
			if (!scene || !utf8Path || !*utf8Path) return SHIT_INVALID_HANDLE;

			// 路径解析：绝对路径 / 直接存在 → 原样；否则按资产根解析。
			std::string path = SafeString(utf8Path);
			if (!std::ifstream(path).good()) {
				const std::string resolved = ResourceManager::ResolveAssetPath(path);
				if (!resolved.empty()) path = resolved;
			}

			std::ifstream in(path, std::ios::binary);
			if (!in) {
				ST_CORE_WARN("[CApi] Scene_InstantiatePrefab：无法打开 Prefab 文件 \"{}\"", path);
				return SHIT_INVALID_HANDLE;
			}
			nlohmann::json doc;
			try {
				in >> doc;
			} catch (const std::exception& e) {
				ST_CORE_WARN("[CApi] Scene_InstantiatePrefab：Prefab JSON 解析失败（{}）：{}", path, e.what());
				return SHIT_INVALID_HANDLE;
			}
			try {
				Prefab prefab = Prefab::FromJson(doc);
				GameObject* go = prefab.instantiate(scene, SafeString(utf8Name));
				return HandleOf(go);
			} catch (const std::exception& e) {
				ST_CORE_WARN("[CApi] Scene_InstantiatePrefab：实例化失败：{}", e.what());
				return SHIT_INVALID_HANDLE;
			}
		}

		int32_t SceneGetSystemCount() {
			Scene* scene = CurrentScene();
			if (!scene) return 0;
			return static_cast<int32_t>(scene->getRegisteredSystemTypeNames().size());
		}

		int32_t SceneGetSystemNameAt(int32_t index, char* buffer, uint32_t capacity) {
			Scene* scene = CurrentScene();
			if (!scene || index < 0) return CopyString("", buffer, capacity);

			const std::vector<std::string> names = scene->getRegisteredSystemTypeNames();
			if (static_cast<size_t>(index) >= names.size()) return CopyString("", buffer, capacity);
			return CopyString(names[static_cast<size_t>(index)], buffer, capacity);
		}

		ShitBool SceneRegisterSystem(const char* typeName) {
			Scene* scene = CurrentScene();
			if (!scene || !typeName) return SHIT_FALSE;
			// `registerSystem(name)` 内部已打 WARN 说明失败原因
			// （类型未注册 / 非 System 派生 / 无工厂），这里只要把指针转布尔。
			return ToShitBool(scene->registerSystem(SafeString(typeName)) != nullptr);
		}

		void SceneUnregisterSystem(const char* typeName) {
			Scene* scene = CurrentScene();
			if (!scene || !typeName) return;
			scene->unregisterSystem(SafeString(typeName));
		}

		void SceneSetSystemPriority(const char* typeName, int32_t priority) {
			Scene* scene = CurrentScene();
			if (!scene || !typeName) return;
			scene->setSystemPriority(SafeString(typeName), priority);
		}

		// ══════════════════════════════════════════════════════════════════
		// GameObject
		// ══════════════════════════════════════════════════════════════════

		ShitBool GameObjectIsAlive(ShitGameObject self) {
			return ToShitBool(ResolveGameObject(self) != nullptr);
		}

		int32_t GameObjectGetName(ShitGameObject self, char* buffer, uint32_t capacity) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return CopyString("", buffer, capacity);
			return CopyString(go->getName(), buffer, capacity);
		}

		void GameObjectSetName(ShitGameObject self, const char* utf8Name) {
			GameObject* go = ResolveGameObject(self);
			if (!go || !utf8Name) return;
			go->setName(SafeString(utf8Name));   // 内部判重 + bumpGeneration
		}

		int32_t GameObjectGetTag(ShitGameObject self, char* buffer, uint32_t capacity) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return CopyString("", buffer, capacity);
			return CopyString(go->getTag(), buffer, capacity);
		}

		void GameObjectSetTag(ShitGameObject self, const char* utf8Tag) {
			GameObject* go = ResolveGameObject(self);
			if (!go || !utf8Tag) return;
			go->setTag(SafeString(utf8Tag));
		}

		ShitBool GameObjectIsActive(ShitGameObject self) {
			GameObject* go = ResolveGameObject(self);
			return ToShitBool(go && go->isActive());
		}

		void GameObjectSetActive(ShitGameObject self, ShitBool active) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return;
			go->setActive(active != SHIT_FALSE);
		}

		ShitBool GameObjectIsActiveInHierarchy(ShitGameObject self) {
			GameObject* go = ResolveGameObject(self);
			return ToShitBool(go && go->isActiveInHierarchy());
		}

		void GameObjectDestroy(ShitGameObject self) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return;
			// `destroy()` 只**标记**（级联标记所有子物体），实际释放由
			// `Scene::update` 的搬移阶段或 `Scene::removeGameObject` 完成。
			// 刻意不走 `Scene::removeGameObject`：那个入口在**编辑态**会立即
			// 销毁，调用方若正在遍历就会拿到已释放的指针。延迟语义对跨语言
			// 调用方是唯一安全的形状（托管侧 `GameObject.Destroy()` 的注释
			// 描述的正是这个行为）。
			go->destroy();
		}

		ShitGameObject GameObjectGetParent(ShitGameObject self) {
			GameObject* go = ResolveGameObject(self);
			return go ? HandleOf(go->getParent()) : SHIT_INVALID_HANDLE;
		}

		void GameObjectSetParent(ShitGameObject self, ShitGameObject parent) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return;
			// parent == 0 时 ResolveGameObject 返回 nullptr = 解除父子关系。
			// 跨场景/成环由 `GameObject::setParent` 内部拒绝并打 WARN。
			go->setParent(ResolveGameObject(parent));
		}

		int32_t GameObjectGetChildren(ShitGameObject self, ShitGameObject* buffer, uint32_t capacity) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return 0;

			const auto& children = go->getChildren();
			const int32_t total = static_cast<int32_t>(children.size());
			if (!buffer || capacity == 0) return total;

			const size_t count = (std::min)(children.size(), static_cast<size_t>(capacity));
			for (size_t i = 0; i < count; ++i) {
				buffer[i] = HandleOf(children[i]);
			}
			return total;
		}

		// ══════════════════════════════════════════════════════════════════
		// 组件
		// ══════════════════════════════════════════════════════════════════

		namespace {

			/// @brief 按类型名查一个已注册类型（限定名优先、裸名兜底，由 TypeRegistry 负责）
			inline const TypeInfo* FindType(const char* typeName) {
				if (!typeName || !*typeName) return nullptr;
				return TypeRegistry::Get(typeName);
			}

		} // namespace

		ShitComponent GameObjectGetComponent(ShitGameObject self, const char* typeName) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return SHIT_INVALID_HANDLE;
			// 先用反射工厂拿到稳定 typeId，再按 typeId 查——而不是
			// `getComponent<T>()` 那种模板路径：C 侧给的是字符串，没有 T。
			const TypeInfo* ti = FindType(typeName);
			if (!ti) return SHIT_INVALID_HANDLE;

			auto& components = go->getComponents();
			auto it = components.find(ti->typeId);
			if (it == components.end() || !it->second) return SHIT_INVALID_HANDLE;
			return HandleOf(it->second.get());
		}

		ShitComponent GameObjectAddComponent(ShitGameObject self, const char* typeName) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return SHIT_INVALID_HANDLE;

			const TypeInfo* ti = FindType(typeName);
			if (!ti) {
				// 类型未注册是脚本里最常见的错误（拼错类名）。这里必须出声：
				// 静默返回 0 会让"挂不上组件"变成一次漫长的排查。
				ST_CORE_WARN("[CApi] GameObject_AddComponent：类型 \"{}\" 未注册于 TypeRegistry"
					"（拼写错误？或插件尚未 RegisterPluginTypes）", typeName ? typeName : "");
				return SHIT_INVALID_HANDLE;
			}

			// 已存在同类型：直接返回已有的（与 `addComponent<T>()` 语义一致，
			// 且组件在 C++ 侧也是"每类型每对象唯一"）。
			{
				auto& components = go->getComponents();
				if (auto it = components.find(ti->typeId); it != components.end() && it->second) {
					return HandleOf(it->second.get());
				}
			}

			if (!ti->factory) {
				// 抽象类型（如 `Behavior` / `RendererComponent` 基类）没有工厂。
				ST_CORE_WARN("[CApi] GameObject_AddComponent：类型 \"{}\" 没有反射工厂"
					"（抽象类？）", typeName ? typeName : "");
				return SHIT_INVALID_HANDLE;
			}

			Component* created = static_cast<Component*>(ti->Create());
			if (!created) {
				ST_CORE_WARN("[CApi] GameObject_AddComponent：类型 \"{}\" 工厂创建失败",
					typeName ? typeName : "");
				return SHIT_INVALID_HANDLE;
			}

			// `addComponentInstance` 接管所有权；若已有同类型会**丢弃**传入
			// 实例并返回已有的指针（内部已打 WARN），返回值可能是别人的。
			Component* attached = go->addComponentInstance(created);
			return HandleOf(attached);
		}

		ShitBool GameObjectRemoveComponent(ShitGameObject self, const char* typeName) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return SHIT_FALSE;

			const TypeInfo* ti = FindType(typeName);
			if (!ti) return SHIT_FALSE;

			auto& components = go->getComponents();
			if (components.find(ti->typeId) == components.end()) return SHIT_FALSE;

			go->removeComponentById(ti->typeId);   // onDetach → onDestroy，UUID 出索引
			return SHIT_TRUE;
		}

		ShitBool GameObjectHasComponent(ShitGameObject self, const char* typeName) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return SHIT_FALSE;
			const TypeInfo* ti = FindType(typeName);
			if (!ti) return SHIT_FALSE;
			auto& components = go->getComponents();
			auto it = components.find(ti->typeId);
			return ToShitBool(it != components.end() && it->second);
		}

		int32_t GameObjectGetComponents(ShitGameObject self, ShitComponent* buffer, uint32_t capacity) {
			GameObject* go = ResolveGameObject(self);
			if (!go) return 0;

			// 按 typeId 升序输出。**必须排序**：`m_components` 是
			// `unordered_map<uint32_t, ...>`，遍历序随 rehash 变化。若直接
			// 按遍历序输出，调用方按"第 i 个组件"缓存索引（编辑器检查器
			// 就这么干）会在每次 rehash 后重新绑定一遍控件——表现为随机
			// 的输入焦点丢失，极难定位。
			std::vector<std::pair<uint32_t, Component*>> entries;
			for (auto& [typeId, comp] : go->getComponents()) {
				if (comp) entries.emplace_back(typeId, comp.get());
			}
			std::sort(entries.begin(), entries.end(),
				[](const auto& a, const auto& b) { return a.first < b.first; });

			const int32_t total = static_cast<int32_t>(entries.size());
			if (!buffer || capacity == 0) return total;

			const size_t count = (std::min)(entries.size(), static_cast<size_t>(capacity));
			for (size_t i = 0; i < count; ++i) {
				buffer[i] = entries[i].second->getUuid();
			}
			return total;
		}

		ShitBool ComponentIsAlive(ShitComponent self) {
			return ToShitBool(ComponentAlive(ResolveComponent(self)));
		}

		int32_t ComponentGetTypeName(ShitComponent self, char* buffer, uint32_t capacity) {
			Component* comp = ResolveComponent(self);
			if (!comp) return CopyString("", buffer, capacity);

			// Phase 3.2：类型身份走 `getTypeInfo()` —— 托管脚本组件靠它拿到
			// 脚本自己的类型名（RTTI 只会给出 "ManagedComponent"）。这就是
			// 托管侧 `Component.GetType()` / `GetComponent<T>()` 的类型校验通道。
			if (const TypeInfo* ti = comp->getTypeInfo()) {
				return CopyString(ti->name, buffer, capacity);
			}
			// 未注册类型：退到 demangle 的 RTTI 名——契约是"总给一个可用名字"，
			// 而不是"注册不全时返回空串"。（托管组件不会走到这里：它们一定已注册，
			// 否则宿主无从枚举它们。）
			return CopyString(DemangleTypeName(typeid(*comp).name()), buffer, capacity);
		}

		uint32_t ComponentGetTypeId(ShitComponent self) {
			Component* comp = ResolveComponent(self);
			return comp ? comp->getTypeId() : 0;
		}

		ShitGameObject ComponentGetOwner(ShitComponent self) {
			Component* comp = ResolveComponent(self);
			return comp ? HandleOf(comp->getOwner()) : SHIT_INVALID_HANDLE;
		}

		// ══════════════════════════════════════════════════════════════════
		// Transform
		// ══════════════════════════════════════════════════════════════════

		namespace {

			inline TransformComponent* TransformOf(GameObject* go) {
				return go ? go->getComponent<TransformComponent>() : nullptr;
			}

		} // namespace

		ShitVector2 TransformGetPosition(ShitGameObject self) {
			TransformComponent* t = TransformOf(ResolveGameObject(self));
			if (!t) return ShitVector2{ 0.0f, 0.0f };
			const Vector2& p = t->getPosition();
			return ShitVector2{ p.x, p.y };
		}

		void TransformSetPosition(ShitGameObject self, ShitVector2 position) {
			TransformComponent* t = TransformOf(ResolveGameObject(self));
			if (!t) return;
			t->setPosition(Vector2{ position.x, position.y });
		}

		ShitVector2 TransformGetScale(ShitGameObject self) {
			TransformComponent* t = TransformOf(ResolveGameObject(self));
			if (!t) return ShitVector2{ 1.0f, 1.0f };   // 中性值 = 不变形
			const Vector2& s = t->getScale();
			return ShitVector2{ s.x, s.y };
		}

		void TransformSetScale(ShitGameObject self, ShitVector2 scale) {
			TransformComponent* t = TransformOf(ResolveGameObject(self));
			if (!t) return;
			t->setScale(Vector2{ scale.x, scale.y });
		}

		float TransformGetRotation(ShitGameObject self) {
			TransformComponent* t = TransformOf(ResolveGameObject(self));
			return t ? t->getRotation() : 0.0f;
		}

		void TransformSetRotation(ShitGameObject self, float degrees) {
			TransformComponent* t = TransformOf(ResolveGameObject(self));
			if (!t) return;
			t->setRotation(degrees);
		}

		// ══════════════════════════════════════════════════════════════════
		// Renderer（基类字段）
		// ══════════════════════════════════════════════════════════════════

		int32_t RendererGetZIndex(ShitComponent self) {
			auto* r = dynamic_cast<RendererComponent*>(ResolveComponent(self));
			return r ? r->getZIndex() : 0;
		}

		void RendererSetZIndex(ShitComponent self, int32_t zIndex) {
			auto* r = dynamic_cast<RendererComponent*>(ResolveComponent(self));
			if (!r) {
				WarnTypeMismatch("Renderer_SetZIndex", "RendererComponent 派生类型");
				return;
			}
			r->setZIndex(zIndex);
		}

		ShitBool RendererIsVisible(ShitComponent self) {
			auto* r = dynamic_cast<RendererComponent*>(ResolveComponent(self));
			return ToShitBool(r && r->isVisible());
		}

		void RendererSetVisible(ShitComponent self, ShitBool visible) {
			auto* r = dynamic_cast<RendererComponent*>(ResolveComponent(self));
			if (!r) {
				WarnTypeMismatch("Renderer_SetVisible", "RendererComponent 派生类型");
				return;
			}
			r->setVisible(visible != SHIT_FALSE);
		}

		// ══════════════════════════════════════════════════════════════════
		// SpriteRenderer
		// ══════════════════════════════════════════════════════════════════

		int32_t SpriteGetTexturePath(ShitComponent self, char* buffer, uint32_t capacity) {
			auto* s = dynamic_cast<SpriteRenderer*>(ResolveComponent(self));
			if (!s) return CopyString("", buffer, capacity);
			// 用**配置的**路径（`m_texturePath`），不是 `getTexturePath()`。
			// 后者读的是 `m_sprite` 里的路径，而 `setTexturePath` 只在纹理
			// 加载成功后才会写它——纹理缺失时它返回空串，于是：
			//   SetTexturePath(p) 之后 GetTexturePath() 拿不到 p。
			// 对一个"设了再读回来"的跨语言 API 来说这是静默失效，
			// 而且只在"资产暂时不在"时才出现（在本机开发时几乎总是命中）。
			return CopyString(s->getConfiguredTexturePath(), buffer, capacity);
		}

		void SpriteSetTexturePath(ShitComponent self, const char* utf8Path) {
			auto* s = dynamic_cast<SpriteRenderer*>(ResolveComponent(self));
			if (!s) {
				WarnTypeMismatch("Sprite_SetTexturePath", "SpriteRenderer");
				return;
			}
			// 内部会立即尝试加载纹理（失败打 WARN，路径仍被记住，下次
			// onAfterDeserialize / 重新设路径时可重试）。
			s->setTexturePath(SafeString(utf8Path));
		}

		ShitBool SpriteIsFlipped(ShitComponent self) {
			auto* s = dynamic_cast<SpriteRenderer*>(ResolveComponent(self));
			return ToShitBool(s && s->isFlipped());
		}

		void SpriteSetFlipped(ShitComponent self, ShitBool flipped) {
			auto* s = dynamic_cast<SpriteRenderer*>(ResolveComponent(self));
			if (!s) {
				WarnTypeMismatch("Sprite_SetFlipped", "SpriteRenderer");
				return;
			}
			s->setFlipped(flipped != SHIT_FALSE);
		}

		// ══════════════════════════════════════════════════════════════════
		// AudioSource
		// ══════════════════════════════════════════════════════════════════

		namespace {

			inline AudioSource* AudioOf(ShitComponent self) {
				return dynamic_cast<AudioSource*>(ResolveComponent(self));
			}

		} // namespace

		int32_t AudioSourceGetAudioPath(ShitComponent self, char* buffer, uint32_t capacity) {
			auto* a = AudioOf(self);
			if (!a) return CopyString("", buffer, capacity);
			return CopyString(a->getAudioPath(), buffer, capacity);
		}

		void AudioSourceSetAudioPath(ShitComponent self, const char* utf8Path) {
			auto* a = AudioOf(self);
			if (!a) {
				WarnTypeMismatch("AudioSource_SetAudioPath", "AudioSource");
				return;
			}
			a->setAudioPath(SafeString(utf8Path));
		}

		void AudioSourcePlay(ShitComponent self) {
			auto* a = AudioOf(self);
			if (!a) {
				WarnTypeMismatch("AudioSource_Play", "AudioSource");
				return;
			}
			a->play();
		}

		void AudioSourceStop(ShitComponent self) {
			auto* a = AudioOf(self);
			if (!a) return;
			a->stop();
		}

		void AudioSourcePause(ShitComponent self) {
			auto* a = AudioOf(self);
			if (!a) return;
			a->pause();
		}

		float AudioSourceGetVolume(ShitComponent self) {
			auto* a = AudioOf(self);
			return a ? a->getVolume() : 0.0f;
		}

		void AudioSourceSetVolume(ShitComponent self, float volume) {
			auto* a = AudioOf(self);
			if (!a) {
				WarnTypeMismatch("AudioSource_SetVolume", "AudioSource");
				return;
			}
			// 钳到 [0,1]：越界音量在 SDL_mixer 里是"乘出来更大声/反相"，
			// 不会报错，所以必须在这里挡住。
			const float clamped = volume < 0.0f ? 0.0f : (volume > 1.0f ? 1.0f : volume);
			a->setVolume(clamped);
		}

		ShitBool AudioSourceIsLoop(ShitComponent self) {
			auto* a = AudioOf(self);
			return ToShitBool(a && a->isLoop());
		}

		void AudioSourceSetLoop(ShitComponent self, ShitBool loop) {
			auto* a = AudioOf(self);
			if (!a) {
				WarnTypeMismatch("AudioSource_SetLoop", "AudioSource");
				return;
			}
			a->setLoop(loop != SHIT_FALSE);
		}

		// ══════════════════════════════════════════════════════════════════
		// RigidBody2D
		// ══════════════════════════════════════════════════════════════════

		namespace {

			inline RigidBody2D* BodyOf(ShitComponent self) {
				return dynamic_cast<RigidBody2D*>(ResolveComponent(self));
			}

		} // namespace

		ShitBool RigidBodyHasValidBody(ShitComponent self) {
			auto* b = BodyOf(self);
			return ToShitBool(b && b->hasValidBody());
		}

		int32_t RigidBodyGetBodyType(ShitComponent self) {
			auto* b = BodyOf(self);
			return b ? static_cast<int32_t>(b->getBodyType()) : static_cast<int32_t>(SHIT_BODY_TYPE_STATIC);
		}

		void RigidBodySetBodyType(ShitComponent self, int32_t bodyType) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_SetBodyType", "RigidBody2D");
				return;
			}
			// 越界值钳到 Static 而不是强转：枚举值来自调用方（可能是脚本里
			// 算出来的数字），强转一个 42 会得到一个编译器假定"不可能是这个值"
			// 的枚举，`switch` 上就是 UB。
			RigidBody2D::Type type = RigidBody2D::Type::Static;
			switch (bodyType) {
			case SHIT_BODY_TYPE_STATIC:    type = RigidBody2D::Type::Static; break;
			case SHIT_BODY_TYPE_KINEMATIC: type = RigidBody2D::Type::Kinematic; break;
			case SHIT_BODY_TYPE_DYNAMIC:   type = RigidBody2D::Type::Dynamic; break;
			default:
				ST_CORE_WARN("[CApi] RigidBody_SetBodyType：非法类型值 {}，按 Static 处理", bodyType);
				break;
			}
			b->setBodyType(type);
		}

		float RigidBodyGetGravityScale(ShitComponent self) {
			auto* b = BodyOf(self);
			return b ? b->getGravityScale() : 0.0f;
		}

		void RigidBodySetGravityScale(ShitComponent self, float scale) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_SetGravityScale", "RigidBody2D");
				return;
			}
			b->setGravityScale(scale);
		}

		float RigidBodyGetLinearDamping(ShitComponent self) {
			auto* b = BodyOf(self);
			return b ? b->getLinearDamping() : 0.0f;
		}

		void RigidBodySetLinearDamping(ShitComponent self, float damping) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_SetLinearDamping", "RigidBody2D");
				return;
			}
			b->setLinearDamping(damping);
		}

		ShitBool RigidBodyIsFixedRotation(ShitComponent self) {
			auto* b = BodyOf(self);
			return ToShitBool(b && b->isFixedRotation());
		}

		void RigidBodySetFixedRotation(ShitComponent self, ShitBool fixed) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_SetFixedRotation", "RigidBody2D");
				return;
			}
			b->setFixedRotation(fixed != SHIT_FALSE);
		}

		ShitVector2 RigidBodyGetLinearVelocity(ShitComponent self) {
			auto* b = BodyOf(self);
			if (!b) return ShitVector2{ 0.0f, 0.0f };
			const Vector2 v = b->getLinearVelocity();
			return ShitVector2{ v.x, v.y };
		}

		void RigidBodySetLinearVelocity(ShitComponent self, ShitVector2 velocity) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_SetLinearVelocity", "RigidBody2D");
				return;
			}
			b->setLinearVelocity(Vector2{ velocity.x, velocity.y });
		}

		void RigidBodyApplyForce(ShitComponent self, ShitVector2 force, ShitBool wake) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_ApplyForce", "RigidBody2D");
				return;
			}
			b->applyForce(Vector2{ force.x, force.y }, wake != SHIT_FALSE);
		}

		void RigidBodyApplyForceToCenter(ShitComponent self, ShitVector2 force, ShitBool wake) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_ApplyForceToCenter", "RigidBody2D");
				return;
			}
			b->applyForceToCenter(Vector2{ force.x, force.y }, wake != SHIT_FALSE);
		}

		void RigidBodyApplyImpulse(ShitComponent self, ShitVector2 impulse, ShitBool wake) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_ApplyImpulse", "RigidBody2D");
				return;
			}
			b->applyImpulse(Vector2{ impulse.x, impulse.y }, wake != SHIT_FALSE);
		}

		void RigidBodySetTransform(ShitComponent self, ShitVector2 position, float rotationDegrees) {
			auto* b = BodyOf(self);
			if (!b) {
				WarnTypeMismatch("RigidBody_SetTransform", "RigidBody2D");
				return;
			}
			b->setTransform(Vector2{ position.x, position.y }, rotationDegrees);
		}

		// ══════════════════════════════════════════════════════════════════
		// 反射字段 / 属性通用访问
		// ══════════════════════════════════════════════════════════════════

		namespace {

			const FieldInfo* FindField(const Component* comp, const char* fieldName) {
				if (!comp || !fieldName || !*fieldName) return nullptr;
				// 沿反射基类链查找：派生组件经反射只登记自己声明的字段，
				// 继承字段（RendererComponent::m_zIndex / Behavior 等）在基类 TypeInfo 上。
				for (const TypeInfo* ti = comp->getTypeInfo(); ti; ti = ti->baseType) {
					for (const FieldInfo& f : ti->fields) {
						if (f.name == fieldName) return &f;
					}
				}
				return nullptr;
			}

			const PropertyInfo* FindProperty(const Component* comp, const char* propertyName) {
				if (!comp || !propertyName || !*propertyName) return nullptr;
				for (const TypeInfo* ti = comp->getTypeInfo(); ti; ti = ti->baseType) {
					for (const PropertyInfo& p : ti->properties) {
						if (p.name == propertyName) return &p;
					}
				}
				return nullptr;
			}

		} // namespace

		int32_t ComponentGetFieldJson(ShitComponent self, const char* fieldName,
			char* buffer, uint32_t capacity) {
			Component* comp = ResolveComponent(self);
			const FieldInfo* f = FindField(comp, fieldName);
			if (!f) return CopyString("", buffer, capacity);
			try {
				const nlohmann::json j = FieldCodec::ToJson(*f, comp);
				if (j.is_null()) return CopyString("", buffer, capacity);
				return CopyString(j.dump(), buffer, capacity);
			} catch (const std::exception&) {
				return CopyString("", buffer, capacity);
			}
		}

		ShitBool ComponentSetFieldJson(ShitComponent self, const char* fieldName,
			const char* jsonText) {
			Component* comp = ResolveComponent(self);
			const FieldInfo* f = FindField(comp, fieldName);
			if (!f || !jsonText) return SHIT_FALSE;
			try {
				const nlohmann::json j = nlohmann::json::parse(jsonText);
				if (!FieldCodec::FromJson(*f, comp, j)) return SHIT_FALSE;
			} catch (const std::exception&) {
				return SHIT_FALSE;
			}
			comp->onFieldChanged(f->name);
			return SHIT_TRUE;
		}

		int32_t ComponentGetPropertyJson(ShitComponent self, const char* propertyName,
			char* buffer, uint32_t capacity) {
			Component* comp = ResolveComponent(self);
			const PropertyInfo* p = FindProperty(comp, propertyName);
			if (!p) return CopyString("", buffer, capacity);
			try {
				const nlohmann::json j = FieldCodec::ToJson(*p, comp);
				if (j.is_null()) return CopyString("", buffer, capacity);
				return CopyString(j.dump(), buffer, capacity);
			} catch (const std::exception&) {
				return CopyString("", buffer, capacity);
			}
		}

		ShitBool ComponentSetPropertyJson(ShitComponent self, const char* propertyName,
			const char* jsonText) {
			Component* comp = ResolveComponent(self);
			const PropertyInfo* p = FindProperty(comp, propertyName);
			if (!p || !jsonText) return SHIT_FALSE;
			try {
				const nlohmann::json j = nlohmann::json::parse(jsonText);
				if (!FieldCodec::FromJson(*p, comp, j)) return SHIT_FALSE;
			} catch (const std::exception&) {
				return SHIT_FALSE;
			}
			comp->onFieldChanged(p->name);
			return SHIT_TRUE;
		}

		// ══════════════════════════════════════════════════════════════════
		// Animator / AnimationComponent / Camera
		// ══════════════════════════════════════════════════════════════════

		namespace {

			inline Animator* AnimatorOf(ShitComponent self) {
				return dynamic_cast<Animator*>(ResolveComponent(self));
			}

			inline AnimationComponent* AnimationOf(ShitComponent self) {
				return dynamic_cast<AnimationComponent*>(ResolveComponent(self));
			}

			inline CameraComponent* CameraOf(ShitComponent self) {
				return dynamic_cast<CameraComponent*>(ResolveComponent(self));
			}

		} // namespace

		void AnimatorSetFloat(ShitComponent self, const char* name, float value) {
			auto* a = AnimatorOf(self);
			if (!a || !name) return;
			a->setFloat(SafeString(name), value);
		}

		void AnimatorSetBool(ShitComponent self, const char* name, ShitBool value) {
			auto* a = AnimatorOf(self);
			if (!a || !name) return;
			a->setBool(SafeString(name), value != SHIT_FALSE);
		}

		void AnimatorSetTrigger(ShitComponent self, const char* name) {
			auto* a = AnimatorOf(self);
			if (!a || !name) return;
			a->setTrigger(SafeString(name));
		}

		int32_t AnimatorGetStateCount(ShitComponent self) {
			auto* a = AnimatorOf(self);
			return a ? a->stateCount() : 0;
		}

		int32_t AnimatorGetCurrentStateIndex(ShitComponent self) {
			auto* a = AnimatorOf(self);
			return a ? a->currentStateIndex() : -1;
		}

		int32_t AnimatorGetCurrentStateName(ShitComponent self, char* buffer, uint32_t capacity) {
			auto* a = AnimatorOf(self);
			if (!a) return CopyString("", buffer, capacity);
			return CopyString(a->currentStateName(), buffer, capacity);
		}

		void AnimatorSetCurrentState(ShitComponent self, int32_t index) {
			auto* a = AnimatorOf(self);
			if (a) a->setCurrentState(index);
		}

		ShitBool AnimationPlay(ShitComponent self, const char* clipName) {
			auto* a = AnimationOf(self);
			if (!a) return SHIT_FALSE;
			const std::string name = SafeString(clipName);
			if (name.empty()) return SHIT_FALSE;
			a->play(name);
			return ToShitBool(a->isPlaying());
		}

		void AnimationStop(ShitComponent self) {
			if (auto* a = AnimationOf(self)) a->stop();
		}

		void AnimationPause(ShitComponent self) {
			if (auto* a = AnimationOf(self)) a->pause();
		}

		void AnimationResume(ShitComponent self) {
			if (auto* a = AnimationOf(self)) a->resume();
		}

		ShitBool AnimationIsPlaying(ShitComponent self) {
			auto* a = AnimationOf(self);
			return ToShitBool(a && a->isPlaying());
		}

		int32_t AnimationGetCurrentName(ShitComponent self, char* buffer, uint32_t capacity) {
			auto* a = AnimationOf(self);
			if (!a) return CopyString("", buffer, capacity);
			return CopyString(a->getCurrentAnimationName(), buffer, capacity);
		}

		ShitVector2 CameraWorldToScreen(ShitComponent self, ShitVector2 worldPosition) {
			auto* c = CameraOf(self);
			if (!c) return ShitVector2{ 0.0f, 0.0f };
			const Vector2 v = c->worldToScreen(Vector2{ worldPosition.x, worldPosition.y });
			return ShitVector2{ v.x, v.y };
		}

		ShitVector2 CameraScreenToWorld(ShitComponent self, ShitVector2 screenPosition) {
			auto* c = CameraOf(self);
			if (!c) return ShitVector2{ 0.0f, 0.0f };
			const Vector2 v = c->screenToWorld(Vector2{ screenPosition.x, screenPosition.y });
			return ShitVector2{ v.x, v.y };
		}

		// ══════════════════════════════════════════════════════════════════
		// 资源
		// ══════════════════════════════════════════════════════════════════

		void ResourceSetAssetRoot(const char* utf8Root) {
			ResourceManager::SetAssetRoot(SafeString(utf8Root));
		}

		int32_t ResourceGetAssetRoot(char* buffer, uint32_t capacity) {
			return CopyString(ResourceManager::GetAssetRoot(), buffer, capacity);
		}

		int32_t ResourceResolvePath(const char* utf8Path, char* buffer, uint32_t capacity) {
			if (!utf8Path) return CopyString("", buffer, capacity);
			// `ResolveAssetPath` 返回**新串**而不是引用，所以必须先落地到
			// 局部变量再拷出去——直接把临时串的 c_str() 传进 CopyString
			// 也是安全的（全表达式里临时还活着），但显式命名更不容易被
			// 后续改动改坏。
			const std::string resolved = ResourceManager::ResolveAssetPath(SafeString(utf8Path));
			return CopyString(resolved, buffer, capacity);
		}

	} // namespace CApi
} // namespace Shit

/* ══════════════════════════════════════════════════════════════════════════
 * C 入口（必须在全局作用域、保持 C 链接）
 *
 * 为什么表是文件级 static 而不是每个函数各导出一个符号：
 *   1. **只有两个导出符号**（`Shit_GetApi` / `Shit_InitReflectionTypes`），
 *      引擎 DLL 的导出表不会随函数数量膨胀。这一点在 Windows 上有实际
 *      影响：每个 dllexport 符号都会进导出目录，几千个函数会让初次
 *      LoadLibrary 变慢，也让 `dumpbin /exports` 彻底失去可读性。
 *   2. 表里的函数**不需要**是导出符号，因此它们的名字可以随便改、
 *      可以加参数、可以被内联优化——只要表里的**槽位**不变就行。
 *      这是"函数表"相对"一堆导出函数"的核心优势：ABI 稳定性只取决于
 *      结构体布局，不取决于符号名。
 * ══════════════════════════════════════════════════════════════════════════ */

namespace {

	using namespace Shit::CApi;

	const ShitApiTable g_shitApi = {
		.structSize = sizeof(ShitApiTable),
		.abiVersion = SHIT_CAPI_ABI_VERSION,

		// ── 日志 ──
		.Log_Write = &LogWrite,

		// ── 时间 ──
		.Time_GetDeltaTime = &TimeGetDeltaTime,
		.Time_GetTotalTime = &TimeGetTotalTime,
		.Time_GetTargetFps = &TimeGetTargetFps,
		.Time_SetTargetFps = &TimeSetTargetFps,

		// ── 输入 ──
		.Input_IsKeyDown               = &InputIsKeyDown,
		.Input_IsKeyPressed            = &InputIsKeyPressed,
		.Input_IsKeyReleased           = &InputIsKeyReleased,
		.Input_IsMouseButtonDown       = &InputIsMouseButtonDown,
		.Input_IsMouseButtonPressed    = &InputIsMouseButtonPressed,
		.Input_IsMouseButtonReleased   = &InputIsMouseButtonReleased,
		.Input_GetMousePosition        = &InputGetMousePosition,
		.Input_GetMouseScroll          = &InputGetMouseScroll,
		.Input_IsActionDown            = &InputIsActionDown,
		.Input_IsActionPressed         = &InputIsActionPressed,
		.Input_IsActionReleased        = &InputIsActionReleased,
		.Input_GetAxis                 = &InputGetAxis,

		// ── 场景 ──
		.Scene_GetName             = &SceneGetName,
		.Scene_GetGeneration       = &SceneGetGeneration,
		.Scene_GetGameObjects      = &SceneGetGameObjects,
		.Scene_FindGameObject      = &SceneFindGameObject,
		.Scene_CreateGameObject    = &SceneCreateGameObject,
		.Scene_LoadFromFile        = &SceneLoadFromFile,
		.Scene_GetSystemCount      = &SceneGetSystemCount,
		.Scene_GetSystemNameAt     = &SceneGetSystemNameAt,
		.Scene_RegisterSystem      = &SceneRegisterSystem,
		.Scene_UnregisterSystem    = &SceneUnregisterSystem,
		.Scene_SetSystemPriority   = &SceneSetSystemPriority,

		// ── GameObject ──
		.GameObject_IsAlive              = &GameObjectIsAlive,
		.GameObject_GetName              = &GameObjectGetName,
		.GameObject_SetName              = &GameObjectSetName,
		.GameObject_GetTag               = &GameObjectGetTag,
		.GameObject_SetTag               = &GameObjectSetTag,
		.GameObject_IsActive             = &GameObjectIsActive,
		.GameObject_SetActive            = &GameObjectSetActive,
		.GameObject_IsActiveInHierarchy  = &GameObjectIsActiveInHierarchy,
		.GameObject_Destroy              = &GameObjectDestroy,
		.GameObject_GetParent            = &GameObjectGetParent,
		.GameObject_SetParent            = &GameObjectSetParent,
		.GameObject_GetChildren          = &GameObjectGetChildren,
		.GameObject_GetComponent         = &GameObjectGetComponent,
		.GameObject_AddComponent         = &GameObjectAddComponent,
		.GameObject_RemoveComponent      = &GameObjectRemoveComponent,
		.GameObject_HasComponent         = &GameObjectHasComponent,
		.GameObject_GetComponents        = &GameObjectGetComponents,

		// ── Component ──
		.Component_IsAlive      = &ComponentIsAlive,
		.Component_GetTypeName  = &ComponentGetTypeName,
		.Component_GetTypeId    = &ComponentGetTypeId,
		.Component_GetOwner     = &ComponentGetOwner,

		// ── Transform ──
		.Transform_GetPosition = &TransformGetPosition,
		.Transform_SetPosition = &TransformSetPosition,
		.Transform_GetScale    = &TransformGetScale,
		.Transform_SetScale    = &TransformSetScale,
		.Transform_GetRotation = &TransformGetRotation,
		.Transform_SetRotation = &TransformSetRotation,

		// ── Renderer ──
		.Renderer_GetZIndex    = &RendererGetZIndex,
		.Renderer_SetZIndex    = &RendererSetZIndex,
		.Renderer_IsVisible    = &RendererIsVisible,
		.Renderer_SetVisible   = &RendererSetVisible,

		// ── SpriteRenderer ──
		.Sprite_GetTexturePath = &SpriteGetTexturePath,
		.Sprite_SetTexturePath = &SpriteSetTexturePath,
		.Sprite_IsFlipped      = &SpriteIsFlipped,
		.Sprite_SetFlipped     = &SpriteSetFlipped,

		// ── AudioSource ──
		.AudioSource_GetAudioPath = &AudioSourceGetAudioPath,
		.AudioSource_SetAudioPath = &AudioSourceSetAudioPath,
		.AudioSource_Play         = &AudioSourcePlay,
		.AudioSource_Stop         = &AudioSourceStop,
		.AudioSource_Pause        = &AudioSourcePause,
		.AudioSource_GetVolume    = &AudioSourceGetVolume,
		.AudioSource_SetVolume    = &AudioSourceSetVolume,
		.AudioSource_IsLoop       = &AudioSourceIsLoop,
		.AudioSource_SetLoop      = &AudioSourceSetLoop,

		// ── RigidBody2D ──
		.RigidBody_HasValidBody        = &RigidBodyHasValidBody,
		.RigidBody_GetBodyType         = &RigidBodyGetBodyType,
		.RigidBody_SetBodyType         = &RigidBodySetBodyType,
		.RigidBody_GetGravityScale     = &RigidBodyGetGravityScale,
		.RigidBody_SetGravityScale     = &RigidBodySetGravityScale,
		.RigidBody_GetLinearDamping    = &RigidBodyGetLinearDamping,
		.RigidBody_SetLinearDamping    = &RigidBodySetLinearDamping,
		.RigidBody_IsFixedRotation     = &RigidBodyIsFixedRotation,
		.RigidBody_SetFixedRotation    = &RigidBodySetFixedRotation,
		.RigidBody_GetLinearVelocity   = &RigidBodyGetLinearVelocity,
		.RigidBody_SetLinearVelocity   = &RigidBodySetLinearVelocity,
		.RigidBody_ApplyForce          = &RigidBodyApplyForce,
		.RigidBody_ApplyForceToCenter  = &RigidBodyApplyForceToCenter,
		.RigidBody_ApplyImpulse        = &RigidBodyApplyImpulse,
		.RigidBody_SetTransform        = &RigidBodySetTransform,

		// ── 资源 ──
		.Resource_SetAssetRoot = &ResourceSetAssetRoot,
		.Resource_GetAssetRoot = &ResourceGetAssetRoot,
		.Resource_ResolvePath  = &ResourceResolvePath,

		// ── 反射字段 / 属性通用访问 ──
		.Component_GetFieldJson    = &ComponentGetFieldJson,
		.Component_SetFieldJson    = &ComponentSetFieldJson,
		.Component_GetPropertyJson = &ComponentGetPropertyJson,
		.Component_SetPropertyJson = &ComponentSetPropertyJson,

		// ── Prefab 实例化 ──
		.Scene_InstantiatePrefab = &SceneInstantiatePrefab,

		// ── Animator / Animation / Camera ──
		.Animator_SetFloat            = &AnimatorSetFloat,
		.Animator_SetBool             = &AnimatorSetBool,
		.Animator_SetTrigger          = &AnimatorSetTrigger,
		.Animator_GetStateCount       = &AnimatorGetStateCount,
		.Animator_GetCurrentStateIndex = &AnimatorGetCurrentStateIndex,
		.Animator_GetCurrentStateName = &AnimatorGetCurrentStateName,
		.Animator_SetCurrentState     = &AnimatorSetCurrentState,
		.Animation_Play               = &AnimationPlay,
		.Animation_Stop               = &AnimationStop,
		.Animation_Pause              = &AnimationPause,
		.Animation_Resume             = &AnimationResume,
		.Animation_IsPlaying          = &AnimationIsPlaying,
		.Animation_GetCurrentName     = &AnimationGetCurrentName,
		.Camera_WorldToScreen         = &CameraWorldToScreen,
		.Camera_ScreenToWorld         = &CameraScreenToWorld,
	};

} // namespace

const ShitApiTable* Shit_GetApi(uint32_t requestedAbiVersion) {
	// 版本不符**不拒绝**：只追加的改动是二进制兼容的，拒绝反而会让
	// "新宿主 + 稍旧的引擎"这种完全可用的组合跑不起来。
	// 但要在日志里说清楚——遇到"某个函数指针是空的"时，这一行是唯一的
	// 线索。用 TRACE 而不是 WARN：版本差异在正常开发迭代里是常态
	// （宿主和引擎各自重编的时机不同），不该每次启动都吓人一跳。
	if (requestedAbiVersion != SHIT_CAPI_ABI_VERSION) {
		ST_CORE_TRACE("[CApi] 宿主 ABI v{} / 引擎 ABI v{}（只追加的差异是兼容的；"
			"宿主应按 structSize 判断可用字段）",
			requestedAbiVersion, SHIT_CAPI_ABI_VERSION);
	}
	return &g_shitApi;
}

void Shit_InitReflectionTypes(void) {
	// 两步都幂等：
	//   - `InitBuiltinTypes` 重复注册走"就地更新、保留原 typeId"分支；
	//   - `RegisterEngineReflectedTypes` 同理（`TypeRegistry::registerType`
	//     对同 qualifiedName 的类型保留原 ID）。
	// 因此纯 C 宿主和 `Game::Init()` 都调用它也不会出问题——这一点很重要，
	// 因为宿主启动顺序不确定，不能让"谁先调"变成隐性前提。
	Shit::TypeRegistry::InitBuiltinTypes();
	Shit::RegisterEngineReflectedTypes();
}
