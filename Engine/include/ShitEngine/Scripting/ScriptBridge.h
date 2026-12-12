#pragma once
/* ══════════════════════════════════════════════════════════════════════════
 * ScriptBridge —— 引擎侧的托管宿主接入点（阶段 3.1/3.2/3.5）
 *
 * ┌─ 职责边界 ─────────────────────────────────────────────────────────────┐
 * │ 这个类是引擎里**唯一**知道 "ShitScriptHost.dll 存在" 的地方。           │
 * │                                                                      │
 * │   1. 加载 / 卸载 `ShitScriptHost.dll`（与 `PluginManager` 同一套        │
 * │      LoadLibrary 逻辑，但**不复用**它——见下）；                        │
 * │   2. 取回 `Shit_CreateScriptHostApi` 导出的函数表；                     │
 * │   3. 把宿主枚举出来的托管类型**注册进 `TypeRegistry`**，并为每个类型    │
 * │      装好 factory（产出 `ManagedComponent` 代理）、字段访问器、元数据；  │
 * │   4. 热重载：卸载屏障 → 卸载程序集 → 重新加载 → 重建类型表。            │
 * │                                                                      │
 * │ 引擎其余部分（BehaviorSystem / Prefab / SceneSerializer / Inspector）  │
 * │ **完全不知道托管的存在** —— 它们只看见普通的 `Component*` 与           │
 * │ `FieldInfo`（accessor 是委托，谁实现的无所谓）。这是 Phase 1.4 把        │
 * │ 「值在哪里」变成可替换的之后拿到的全部好处。                            │
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 为什么不复用 PluginManager ───────────────────────────────────────────┐
 * │ `ARCHITECTURE_ROADMAP.md` §4 原本设想「`ShitScriptHost.dll` 实现       │
 * │ PluginManager 的 4 个导出函数，于是加载/卸载零改动」。落地时放弃了这个   │
 * │ 方案，理由是**它会把两种完全不同的东西塞进同一个抽象**：                │
 * │                                                                      │
 * │   - C++ 插件：`RegisterPluginTypes()` **在引擎进程内**直接调            │
 * │     `TypeRegistry::Register`。类型定义在 DLL 里，factory 是 DLL 里的   │
 * │     函数指针，`UnregisterTypesBySource` 清掉它们就完事。               │
 * │                                                                      │
 * │   - 托管宿主：类型定义**在 CLR 里**，factory 必须回调 `Host_CreateInstance`│
 * │     才能建实例；而类型**本来就不在引擎进程的 TypeRegistry 里**——需要     │
 * │     先问宿主「你有哪些类型」（`Host_GetTypeDescriptor`），再翻译成        │
 * │     `TypeInfo` 装上。这是一段引擎必须主动执行的**注册流程**，不是一次    │
 * │     DLL 回调。                                                        │
 * │                                                                      │
 * │ 强行合并的后果是 `PluginManager` 里出现「如果这个插件是托管的就…」的     │
 * │ 分支，而那个分支要做的事（描述符翻译、访问器安装）与插件加载毫无关系。   │
 * │ 分开之后两边各自简单：`PluginManager` 继续只管 C++ 插件（一行不改），    │
 * │ `ScriptBridge` 只管托管宿主。共享的只是最底下那 30 行 LoadLibrary 包装。 │
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * 引擎在**没有 .NET 的机器上也能编译和运行**：本文件不 include 任何托管相关
 * 头、不链接 hostfxr。宿主 DLL 是运行时按路径尝试加载的，找不到就
 * `IsAvailable()` 为假，其余一切照常（纯 C++ 项目不受任何影响）。
 */

#include "ShitEngine/Core/Core.h"
#include "ShitEngine/CApi/ShitScriptHostApi.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Shit {

	class ManagedComponent;
	struct TypeInfo;

	/**
	 * @brief 托管脚本宿主接入点（进程级单例，跟随当前 `EngineContext` 的
	 *        `TypeRegistry` 工作）
	 *
	 * 生命周期：
	 *   `Load(hostDllPath, assemblyPath)` → 注册类型 → 正常使用
	 *   `Unload()` 必须在**场景销毁之后**调用（否则场景里的 `ManagedComponent`
	 *   还在，而宿主的实例表已经没了）
	 */
	class SHIT_API ScriptBridge final {
	public:
		/// @brief 进程级实例
		static ScriptBridge& Get();

		/**
		 * @brief 加载宿主 DLL 并注册全部托管脚本类型
		 * @param hostDllPath `ShitScriptHost.dll` 路径（UTF-8）
		 * @param assemblyPath 脚本程序集路径（`.dll`，UTF-8）；空 = 让宿主自己找
		 * @return 成功返回 true；失败时 `GetLastHostError()` 说明原因
		 *
		 * 失败是**可恢复的**：托管脚本不可用，但引擎与 C++ 插件照常工作。
		 * 这是刻意的容错（没有 .NET 的机器上不该整个引擎起不来）。
		 */
		bool Load(const std::string& hostDllPath, const std::string& assemblyPath);

		/**
		 * @brief 卸载宿主（先清类型、再释放 DLL）
		 *
		 * 顺序不可换：`TypeRegistry` 里的 `TypeInfo` 持有指向宿主代码的
		 * `std::function`（factory / 字段访问器）。先 `FreeLibrary` 会让这些
		 * 委托悬垂 —— 与 `PluginManager::UnloadAll` 的 `UnregisterTypesBySource`
		 * 是同一个道理。
		 */
		void Unload();

		/// @brief 宿主是否已加载并就绪
		bool IsAvailable() const { return m_api != nullptr && m_api->Host_IsReady(); }

		/// @brief 宿主函数表（未加载返回 nullptr）
		const ShitScriptHostApi* Api() const { return m_api; }

		/**
		 * @brief 按脚本类型 ID 创建一个代理组件（注册时装进 factory 的入口）
		 * @param scriptTypeId 脚本类型稳定 ID
		 * @return 新组件（调用方接管所有权）；失败返回 nullptr
		 */
		ManagedComponent* CreateComponent(uint32_t scriptTypeId);

		/**
		 * @brief 热重载：卸载屏障 → 卸载程序集 → 重载 → 重建类型表（阶段 3.5）
		 * @param newAssemblyPath 新程序集路径；空 = 原地重载
		 * @return 成功返回 true
		 *
		 * **调用前必须由调用方保证场景里已无 `ManagedComponent`**（或已全部
		 * `releaseScriptForReload()`）。本函数不做这件事——它看不见场景，
		 * 而"遍历场景销毁组件"是 `Scene` 的职责。编辑器侧的 `preview.cpp` 是
		 * 这个顺序的唯一编排者。
		 */
		bool Reload(const std::string& newAssemblyPath);

		/**
		 * @brief 热重载的**场景侧**编排（引擎内唯一正确的顺序）
		 *
		 * 做三件事，顺序不可变：
		 *   1. 遍历当前场景，对每个 `ManagedComponent` 调 `releaseScriptForReload()`
		 *   2. `Reload(assemblyPath)`（此时宿主可以安全卸载程序集）
		 *   3. 再次遍历，对每个 `ManagedComponent` 调 `rebuildScriptAfterReload()`
		 *
		 * 为什么要单独一个入口而不是让编辑器自己写这三步：这三步的顺序错了就是
		 * UAF（旧程序集已卸载、组件还持有 GCHandle），而"记住三步顺序"不该是
		 * 调用方的负担。**字段值不在托管侧、`.scene` 快照恢复也由场景负责**，
		 * 所以重载后位置/已改字段天然不丢（见 `ARCHITECTURE_ROADMAP.md` 3.5 验收）。
		 */
		bool ReloadWithSceneBarrier(const std::string& newAssemblyPath);

		/// @brief 最近一次失败的描述（空串 = 无失败）
		const std::string& GetLastHostError() const { return m_lastError; }

		/// @brief 已注册的托管脚本类型名（诊断/日志用）
		const std::vector<std::string>& GetRegisteredTypeNames() const { return m_registeredNames; }

		ScriptBridge(const ScriptBridge&) = delete;
		ScriptBridge& operator=(const ScriptBridge&) = delete;

	private:
		ScriptBridge() = default;
		~ScriptBridge();

		/// @brief 取宿主函数表并校验版本/structSize
		bool acquireApi();

		/// @brief 问宿主枚举类型，逐个翻译成 `TypeInfo` 注册进 `TypeRegistry`
		bool registerManagedTypes();

		/// @brief 清掉本桥注册的全部类型（卸载/重载前）
		void unregisterManagedTypes();

		/// @brief 平台抽象的 DLL 加载（与 `PluginManager` 同一套语义）
		void* loadLibrary(const std::string& path);
		void  freeLibrary(void* handle);
		void* getSymbol(void* handle, const char* name);

		void  setError(const std::string& msg);

		void*                   m_module = nullptr;
		const ShitScriptHostApi* m_api   = nullptr;
		std::string             m_hostPath;
		std::string             m_assemblyPath;
		std::string             m_lastError;
		std::vector<std::string> m_registeredNames;

		/// 注册来源标记（与 `PluginManager` 同一条通道：`TypeRegistry::setRegistrationSource`）
		/// 用固定字符串而非路径，保证"清掉上一次注册的"能精确命中。
		static constexpr const char* kSourceTag = "__managed_scripts__";
	};

} // namespace Shit
