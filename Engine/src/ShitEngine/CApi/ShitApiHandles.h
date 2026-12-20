#pragma once
/* ══════════════════════════════════════════════════════════════════════════
 * 跨语言句柄 <-> 引擎指针 的双向映射（C ABI 内部实现，**不对外暴露**）
 *
 * ┌─ 为什么需要一层映射，而不是"句柄就是指针值" ────────────────────────────┐
 * │ 分配器会复用刚释放的内存。若把 `GameObject*` 直接当句柄发给调用方，     │
 * │ 那么"销毁 A、随后创建 B（恰好占用 A 的地址）"会让 A 的旧句柄**静默**   │
 * │ 指向 B。调用方做的事于是全错，但没有任何一处报错——这是最难查的一类     │
 * │ BUG，本项目在 `typeId` / `Component::uuid` 上已经用"永不复用"堵过一次。 │
 * │                                                                    │
 * │ 因此这一层的唯一职责是：**保证句柄永不复用，且失效后有明确的否定答案**。 │
 * │   句柄 = 对象上的 `getUuid()`（单调分配，见 GenerateGameObjectUuid）  │
 * │ 组件句柄 = `Component::getUuid()`（64 位随机，"随机不重复"已有实据）。  │
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 为什么用"按句柄验证"而不是"反向表" ─────────────────────────────────┐
 * │ 最直觉的实现是维护 `unordered_map<uint64_t, GameObject*>`。它有个致命  │
 * │ 缺口：**对象销毁的那一刻必须在表里删除条目**，而这个引擎销毁对象的地方 │
 * │ 有好几处（`Scene::update` 的延迟清理、`Scene::removeGameObject` 的两条  │
 * │ 路径、`Scene::destroy`、`GameObject::clean`），任何一处漏了就是一条     │
 * │ 能解引用的悬垂指针。                                                     │
 * │ 让"正确性"依赖"所有销毁路径都记得通知我"，是给自己埋雷。              │
 * │                                                                    │
 * │ 这里反过来做：**句柄 → 指针的解析是"现查"，不是"查表"**。            │
 * │   1. 取当前场景（`SceneManager::GetCurrentScene()`，每次都重新取）；   │
 * │   2. 在场景里按 `getUuid()` 找到对象。                                 │
 * │ 找不到 = 已销毁 / 不在当前场景 = 句柄失效。**没有需要清理的状态，       │
 * │ 于是没有"漏清理"这种 bug**。代价是每次调用一次线性扫描——而对象数在     │
 * │ 千级，且这个调用只在脚本/宿主跨边界时发生（不是引擎内每帧每对象），      │
 * │ 完全可接受。真到了瓶颈，正确的做法是给 `Scene` 加一个 uuid→对象索引      │
 * │ （它已经有 `m_uuidMap`，只是键是组件 UUID），而不是在这里加缓存。       │
 * └──────────────────────────────────────────────────────────────────────┘
 */

#include "ShitEngine/CApi/ShitApi.h"

namespace Shit {
	class GameObject;
	class Component;
	class Scene;

	namespace CApi {

		/// @brief 取当前场景；无场景返回 nullptr（所有解析先过这一步）
		Scene* CurrentScene();

		/// @brief 句柄 → 对象指针。失效句柄返回 nullptr（**不是**查表失败，而是查不到）
		GameObject* ResolveGameObject(ShitGameObject handle);

		/// @brief 组件句柄 → 组件指针。失效句柄返回 nullptr
		Component* ResolveComponent(ShitComponent handle);

		/// @brief 对象句柄（`m_uuid`）。nullptr → 0
		ShitGameObject HandleOf(const GameObject* gameObject);

		/// @brief 组件句柄（`getUuid()`）。nullptr → 0
		ShitComponent HandleOf(const Component* component);

		/// @brief 组件存活判定：能解析出指针，且所属对象仍在场景中
		///
		/// 为什么不能只判 `ResolveComponent() != nullptr`：已标记销毁但尚未被
		/// 清理的对象，其组件仍在 `m_components` 里、UUID 仍能在 `m_uuidMap`
		/// 里查到，但逻辑上已经死了。与 `GameObject_IsAlive` 的语义对齐
		/// （那里也刻意让"已标记销毁"暂时返回真——见 ShitApi.h）。
		bool ComponentAlive(const Component* component);

		/// @brief 字符串输出（两趟协议 + UTF-8 码点边界截断）的统一实现
		///
		/// 所有"返回名字"的函数都走它，避免 12 个函数各写一遍截断逻辑然后
		/// 其中三个写错。返回值 = 完整内容的字节数（不含 NUL）。
		int32_t CopyString(const char* source, char* buffer, uint32_t capacity);

		/// @brief 同上，但源是 `std::string`
		int32_t CopyString(const std::string& source, char* buffer, uint32_t capacity);

	} // namespace CApi
} // namespace Shit
