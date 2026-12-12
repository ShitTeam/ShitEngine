#pragma once
/* ══════════════════════════════════════════════════════════════════════════
 * ManagedComponent —— 托管脚本组件在 C++ 侧的**代理**（阶段 3.2）
 *
 * ┌─ 为什么不"把 C# 对象当组件" ───────────────────────────────────────────┐
 * │ `GameObject` 用 `unique_ptr<Component>` 持有组件、组件有虚析构、         │
 * │ `BehaviorSystem` 只认 `Behavior*`（`BehaviorSystem.cpp` 的遍历就是        │
 * │ `m_behaviors` 里的裸指针）。要复用这一整套，组件就必须是**真正的 C++     │
 * │ 对象**。所以托管脚本的形态是：                                          │
 * │                                                                      │
 * │     ManagedComponent（真 C++ 对象，Behavior 子类）                   │
 * │        └─ 持有一个 `GCHandle` 强引用 → C# 的 ScriptBehaviour 实例      │
 * │                                                                      │
 * │ 所有权 / 生命周期 / 虚派发全部沿用现有机制，**一行为都不改**。           │
 * │ 这不是妥协：Unity 的 IL2CPP 也是同一思路（托管对象由原生代理持有）。    │
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 它为什么必须覆写 getTypeInfo() ───────────────────────────────────────┐
 * │ 一个 `ManagedComponent` C++ 类服务 **N 个**托管脚本类型（`Player` /      │
 * │ `Enemy` / `Bullet`…）。若身份仍由 `typeid(*this)` 决定，那么：           │
 * │   - 所有脚本会拿到同一个 typeId → `GameObject` 的组件键塌进一个桶，      │
 * │     同一对象挂两个不同脚本时后者被**静默丢弃**；                        │
 * │   - `.scene` 里托管组件的 `type` 会写成 `"ManagedComponent"` →          │
 * │     重开场景后脚本全变基类、字段全丢；                                 │
 * │   - 检查器按 `ManagedComponent` 的字段集渲染，而不是脚本自己的 `[Export]`。│
 * │ 所以这里返回**脚本自己的** `TypeInfo`（按 `m_scriptTypeId` 现查，不缓存    │
 * │ 指针——热重载会注销旧 `TypeInfo`，缓存指针会悬垂，见 3.5）。              │
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * 线程模型：与全引擎一致 —— 只在主线程。托管侧 `Scripting/` 刻意不暴露
 * 任何 `async`/`Task`/`Thread` API，宿主入口做线程断言。
 *
 * 消费者：`ScriptBridge`（创建/注册）、`BehaviorSystem`（驱动钩子）、
 *         `Prefab` / `SceneSerializer`（字段序列化走 TypeInfo 的访问器）、
 *         `Editor/inspector`（字段控件走同一套 accessor —— 一行不改）。
 */

#include "ShitEngine/Component/Behavior.h"

#include "ShitEngine/CApi/ShitScriptHostApi.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Shit {

	class SHIT_API ManagedComponent final : public Behavior {
		SHIT_REFLECT_BODY(ManagedComponent)

	public:
		/**
		 * @brief 构造一个绑定到指定脚本类型的代理
		 * @param scriptTypeId 脚本类型在反射表里的稳定 ID（`TypeInfo::typeId`）
		 *
		 * 为什么传 **typeId 而不是 `TypeInfo*`**：热重载会注销旧类型并注册新的
		 * `TypeInfo`，旧指针会变成悬垂。typeId 是一条**永不清理**的账本
		 * （`TypeRegistry::m_stableIdsByName`），跨重载稳定。
		 */
		explicit ManagedComponent(uint32_t scriptTypeId);
		~ManagedComponent() override;

		ManagedComponent(const ManagedComponent&) = delete;
		ManagedComponent& operator=(const ManagedComponent&) = delete;

		// ── 类型身份（覆写：见文件头的说明）──
		const TypeInfo* getTypeInfo() const override;

		/// @brief 脚本类型的稳定 ID
		uint32_t getScriptTypeId() const { return m_scriptTypeId; }

		/// @brief 脚本类型名（裸名；调试与日志用）
		std::string getScriptTypeName() const;

		/// @brief 宿主侧脚本实例句柄（0 = 未创建/已销毁；诊断用）
		ShitScriptInstance getScriptInstance() const { return m_script; }

		/**
		 * @brief 创建托管实例（引擎在组件挂载后调用一次）
		 * @return 成功返回 true
		 *
		 * **必须在 owner 与 uuid 都就绪之后**：托管侧 `Component.Owner` / `Uuid`
		 * 直接读这两个值。`onCreate` 里引擎还没把本组件写进场景 uuid 索引，
		 * 因此那一刻托管侧 `IsValid` 为假 —— 这是刻意的顺序（见
		 * `ShitScriptHostApi.h` 的 `Host_CreateInstance` 说明）。
		 *
		 * 实例建成后会把**挂载前暂存的字段写入重放一遍**（见
		 * `queuePendingFieldWrite` 的说明）—— 这是 `.scene` 字段能活过
		 * "先写字段、后挂载"这个顺序的唯一原因。
		 */
		bool ensureScriptInstance();

		/**
		 * @brief 实例未就绪时暂存一次字段写入（供实例建成后重放）
		 *
		 * ── 为什么需要它（真实缺陷，非防御性代码）────────────────────────────
		 * `Prefab::applyInternal` 的顺序是：**先**用工厂建组件 → **再**把
		 * `.scene` 里的字段逐个 `FieldCodec::FromJson` 写进去 → **最后**
		 * `addComponentInstance` 挂载。而托管实例只在挂载后
		 * （`ManagedComponent::onAttach`）才创建 —— 于是字段写入的那一刻
		 * `m_script == 0`，写访问器找不到实例，返回 false，
		 * `Prefab` 打一条「字段 X 无法从 JSON 恢复」的 WARN，**值直接丢失**。
		 *
		 * 症状是"保存场景时字段是对的，重新打开就变回 C# 里写的默认值"，
		 * 而且每个字段都刷一条 WARN —— 看起来像序列化格式坏了，实际是
		 * 时序问题。原生组件没有这个矛盾（字段就在 C++ 对象内存里，随对象
		 * 一起存在），只有托管组件才有"字段在别处"这个第二层。
		 *
		 * 所以这里把值先存下来，等 `ensureScriptInstance()` 成功后按原顺序
		 * 重放。重放走**与写入完全相同的路径**（`Script_WriteField`），
		 * 不另造一套编码。
		 *
		 * 只在实例未就绪时才走这条路；实例已存在时写入是即时的（正常编辑）。
		 */
		void queuePendingFieldWrite(std::string fieldName, std::string jsonValue);

		/// @brief 是否有待重放的字段写入（诊断/测试用）
		bool hasPendingFieldWrites() const { return !m_pendingWrites.empty(); }

		// ── 生命周期（全部转发到托管侧，语义与 C++ 逐一对应）──
		void onCreate() override;
		void onAttach() override;
		void onStart() override;
		void onFixedUpdate(float fixedDt) override;
		void onUpdate() override;
		void onCollisionEnter(GameObject* other) override;
		void onCollisionStay(GameObject* other) override;
		void onCollisionExit(GameObject* other) override;
		void onDetach() override;
		void onDestroy() override;
		void onAfterDeserialize() override;
		void onFieldChanged(const std::string& fieldName) override;

		/**
		 * @brief 热重载前的卸载屏障（阶段 3.5）
		 *
		 * 顺序硬约束：**先**让本组件释放托管实例（`Host_DestroyInstance`
		 * 释放 `GCHandle`），**再**卸载程序集。反过来就是 UAF——旧程序集
		 * 已解除映射，而组件还持有它的 `GCHandle`。
		 *
		 * 与 `onDestroy` 的区别：这里**不**调 `OnDestroy` 钩子（脚本代码
		 * 即将被卸载，让它在卸载前再跑一遍没有意义且可能触碰已失效状态），
		 * 只是释放引用。且不清 `m_scriptTypeId` —— 重载后同名类型拿回同一个
		 * typeId（`TypeRegistry` 的永久账本），代理可以直接重连。
		 */
		void releaseScriptForReload();

		/// @brief 热重载后重建托管实例（钩子已重置为未启动）
		bool rebuildScriptAfterReload();

	private:
		/// 统一转发入口：拿实例 → 调宿主 → 失败只记一次日志
		void invoke(int32_t hook, float number = 0.0f,
		            uint64_t other = 0, const char* text = nullptr);

		uint32_t           m_scriptTypeId = 0;
		ShitScriptInstance m_script       = 0;
		bool               m_reportedMissing = false; ///< 宿主不可用时只报一次（避免每帧刷屏）

		/**
		 * @brief 实例未就绪期间暂存的字段写入（名称 + 已编码好的 JSON 文本）
		 *
		 * 用 `vector` 而不是 `map`：重放顺序应与写入顺序一致，而字段之间的
		 * 依赖（一个字段的 setter 读另一个字段）在托管侧是用户代码，谁也
		 * 不知道哪个顺序对 —— 保持原序是最不容易错的选择。
		 *
		 * 存**已编码的 JSON 文本**而不是 `FieldValue`：`FieldValue` 里含
		 * `std::string`/容器，复制它没有额外好处，而 JSON 文本就是
		 * `Script_WriteField` 的入参形态，重放时零转换。
		 */
		std::vector<std::pair<std::string, std::string>> m_pendingWrites;
	};

} // namespace Shit
