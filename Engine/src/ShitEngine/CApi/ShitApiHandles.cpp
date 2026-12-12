#include "ShitEngine/Core/pch.h"

#include "ShitApiHandles.h"

#include "ShitEngine/Scene/Scene.h"
#include "ShitEngine/Scene/SceneManager.h"
#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/Component/Component.h"

#include <cstring>

namespace Shit {
	namespace CApi {

		Scene* CurrentScene() {
			return SceneManager::GetCurrentScene();
		}

		// ── 句柄 → 指针（现查，不留可失效缓存；见头文件的设计说明）────────

		GameObject* ResolveGameObject(ShitGameObject handle) {
			if (handle == SHIT_INVALID_HANDLE) return nullptr;
			Scene* scene = CurrentScene();
			if (!scene) return nullptr;

			// 线性扫描，覆盖**正式容器 + 延迟添加队列**（`collectGameObjects`）。
			// 为什么必须覆盖 pending：运行态 `createGameObject` 把对象放进
			// pending、返回的却已经是可以用的指针；若句柄解析只认正式容器，
			// 那么"刚创建的对象"在整整一帧里都会被判为已销毁——脚本里
			// `Scene.CreateGameObject(...)` 之后立刻 `SetPosition` 会静默失效，
			// 而且没有任何报错。
			//
			// 为什么不用 `unordered_map<uuid, GameObject*>`：那张表必须在对象
			// 销毁的**每一处**被同步擦除（本项目有 5 条销毁路径），漏一处就是
			// 可解引用的悬垂指针。这里没有需要维护的状态，于是不存在"漏清理"
			// 这种 bug。
			for (GameObject* go : scene->collectGameObjects()) {
				if (go->getUuid() == handle) return go;
			}
			return nullptr;
		}

		Component* ResolveComponent(ShitComponent handle) {
			if (handle == SHIT_INVALID_HANDLE) return nullptr;
			// 复用 `Scene::componentByUuid`：它已经维护了组件 UUID 索引
			// （`m_uuidMap`），并保证组件移除/对象销毁后查不到（永不悬垂）。
			//
			// 注意这里**可以**用索引而对象不能，原因是现成的：组件的 UUID
			// 索引本来就存在且生命周期由 `Scene::indexComponentUuid` /
			// `unindexComponentUuid` 在挂载/卸下两处统一维护（已经过多轮
			// 验证）；对象没有这样的索引，新建一个就要面对同样的"所有销毁
			// 路径都要记得擦"的问题。
			Scene* scene = CurrentScene();
			if (!scene) return nullptr;
			return scene->componentByUuid(handle);
		}

		ShitGameObject HandleOf(const GameObject* gameObject) {
			return gameObject ? gameObject->getUuid() : SHIT_INVALID_HANDLE;
		}

		ShitComponent HandleOf(const Component* component) {
			return component ? component->getUuid() : SHIT_INVALID_HANDLE;
		}

		bool ComponentAlive(const Component* component) {
			if (!component) return false;
			const GameObject* owner = component->getOwner();
			if (!owner) return false;
			// 所属对象仍必须在当前场景里（跨场景切换后，旧场景的组件指针
			// 已经随场景销毁而释放，此处只需确认"能按句柄查到且对象在场"）。
			// ResolveGameObject 是现查，因此这一步同时完成了存活性验证。
			return ResolveGameObject(HandleOf(owner)) != nullptr;
		}

		// ── 字符串输出 ────────────────────────────────────────────────────

		int32_t CopyString(const char* source, char* buffer, uint32_t capacity) {
			// 三件事一次做完，避免每个调用点各写一遍然后其中几个写错：
			//   1. 空源 → 0 长度 + 合法空串（调用方不用判 NULL）
			//   2. NULL/0 容量 → 纯查询，不写
			//   3. 截断时退到 UTF-8 码点边界
			if (!source) {
				if (buffer && capacity > 0) buffer[0] = '\0';
				return 0;
			}

			const size_t length = std::strlen(source);
			if (!buffer || capacity == 0) {
				return static_cast<int32_t>(length);
			}

			if (length < static_cast<size_t>(capacity)) {
				std::memcpy(buffer, source, length);
				buffer[length] = '\0';
				return static_cast<int32_t>(length);
			}

			// 放不下：先按容量硬切，再退回码点边界。
			//
			// UTF-8 的续字节形如 0b10xxxxxx。要写入的内容最多 capacity-1 字节
			// （留 1 字节给 NUL），也就是 [0, capacity-1)。若 source[capacity-1]
			// 是续字节，说明跨越该位置的那个字符只写了一半，必须把整个字符
			// 排掉——所以往前退到它的起始字节，然后只写 [0, 起始字节) 这一段。
			//
			// 为什么必须在码点边界截断而不是简单切 bytes：本项目的对象名/
			// 组件显示名大量是中文（"玩家"、"地面碰撞体"），半个汉字在编辑器
			// 里显示成乱码方块，而且会污染日志检索。
			size_t cut = static_cast<size_t>(capacity) - 1;
			while (cut > 0 && (static_cast<unsigned char>(source[cut]) & 0xC0) == 0x80) {
				--cut;
			}

			if (cut == 0) {
				// 一路退到 0：说明 source[0..capacity-1] 全是续字节，输入本身
				// 不是合法 UTF-8（合法 UTF-8 不会以续字节开头）。此时退化成
				// 硬截断——至少保证调用方拿到的是合法 C 字符串，而不是
				// 一个空串（空串会被误读成"这个名字是空的"）。
				cut = static_cast<size_t>(capacity) - 1;
			}

			std::memcpy(buffer, source, cut);
			buffer[cut] = '\0';
			return static_cast<int32_t>(cut);
		}

		int32_t CopyString(const std::string& source, char* buffer, uint32_t capacity) {
			// std::string 可能含内嵌 NUL（虽然正常情况下不会）。这里按
			// `c_str()` 处理——与 C 侧"以 NUL 结尾"的契约一致，不做特例。
			return CopyString(source.c_str(), buffer, capacity);
		}

	} // namespace CApi
} // namespace Shit
