#pragma once
#include "../Core/Config.h"
#include "../Reflection/Macros.h"

#include <cstdint>

namespace Shit {
	class GameObject; // 前向声明
	class System;     // 前向声明（friend：系统销毁时重置认领组件的注册状态）
	struct TypeInfo;  // 前向声明（getTypeInfo 返回它，定义在 Reflection/TypeInfo.h）

	/// @brief 生成随机组件 UUID（64 位；0 保留为空引用，永不返回 0）
	SHIT_API uint64_t GenerateComponentUuid();

	class Component;

	/**
	 * @brief 取组件的**稳定类型 ID**（阶段 3.2：类型身份的唯一入口）
	 *
	 * 规则：优先用 `component->getTypeInfo()->typeId`（托管组件靠它拿到脚本
	 * 自己的 ID）；类型尚未注册时退回 `TypeRegistry::TypeIdOf(typeid(*))`
	 * ——后者对未注册类型也会惰性分配一个非 0 ID，因此"反射表未初始化就
	 * 挂组件"不会让全部组件塌进 0 号槽。
	 *
	 * **为什么必须是自由函数而不是 `Component::getTypeId()`**：后者是成员
	 * `m_typeId`，由 `GameObject` 在挂载时**写入**——而计算 ID 正是挂载的第
	 * 一步，那时成员还是 0。两者名字相近但时机相反，故分开命名。
	 *
	 * 所有"按类型身份查组件"的地方都应走它，不要自己写
	 * `TypeRegistry::Get(typeid(*comp))`：那对托管组件是错的（见
	 * `Component::getTypeInfo` 的说明）。
	 */
	SHIT_API uint32_t ComponentTypeIdOf(const Component* component);

	/**
	 * @brief 组件基类
	 *
	 * 所有组件必须继承此类。
	 *
	 * 生命周期（按调用顺序）：
	 *   onCreate  — 组件刚被构造、已绑定 owner，尚未挂载到场景
	 *   onAttach  — 组件所属 GameObject 进入活动场景时
	 *   onDetach  — 组件即将从场景中移除时（在 onDestroy 前调用）
	 *   onDestroy — 组件被销毁时
	 */
	class SHIT_API SHIT_REFLECT(BlackList) Component {
		friend class GameObject; // 只能通过GameObject初始化组件
		friend class System;     // 系统销毁时通过 System::resetComponent 重置组件注册状态
		SHIT_REFLECT_BODY(Component)

	public:
		Component();
		virtual ~Component() = default;

		virtual void onCreate() {}   // 组件创建时（有 owner，但可能尚未挂到场景）
		/// @brief 组件挂载到活动场景时。**基类默认实现是唯一的注册入口**：
		/// 向 Scene 广播挂载，由 `onComponentAttached` 返回 true 的 System 认领并写 m_isRegistered。
		/// 子类覆写时必须先调用 `Component::onAttach()`——不要再自己写
		/// `m_isRegistered = scene->registerComponent(this)`（那段样板曾在 6 个组件族里各抄一遍）。
		virtual void onAttach();
		/// @brief 组件从场景卸下时。**基类默认实现是唯一的注销入口**：
		/// 向 Scene 广播卸下并清 m_isRegistered。子类覆写时必须先调用 `Component::onDetach()`。
		virtual void onDetach();
		virtual void onDestroy() {}  // 组件销毁时

		/// 反序列化完成后回调（Prefab::apply 逐组件调用一次，字段已写入）。
		/// 用于重建"直写字段绕过了 setter、无法自动触发的引擎状态"（如精灵纹理加载）。
		virtual void onAfterDeserialize() {}

		/// 检查器直接写反射字段后回调（字段名）。用于绕过 setter 的直写完成后
		/// 重新同步引擎状态（如 Box2D 刚体/形状）。默认无操作。
		virtual void onFieldChanged(const std::string& fieldName) { (void)fieldName; }

		// 禁止拷贝和移动
		Component(const Component&) = delete;
		Component& operator=(const Component&) = delete;
		Component(Component&&) = delete;
		Component& operator=(Component&&) = delete;

		GameObject* getOwner() const { return m_owner; }
		bool isRegistered() const { return m_isRegistered; }

		/// @brief 组件的稳定类型 ID（Phase 1.2：跨语言身份，C# 组件同样适用）
		///
		/// 由 GameObject 在挂载时写入（见 `setTypeId`）。未挂载时为 0。
		/// 与 `typeid(*this)` 的区别：这是**与语言无关的稳定数字**，不受编译器
		/// RTTI 布局影响，也不依赖类型是否已注册进反射表。
		uint32_t getTypeId() const { return m_typeId; }

		/// @brief 组件在反射表里的类型身份（阶段 3.2）
		///
		/// **这是「这个组件是什么类型」的唯一正确答案**，序列化 / 检查器 / 预制体
		/// 捕获 / 稳定 typeId 分配都必须走它，**不要再用 `typeid(*component)`**。
		///
		/// 为什么（托管组件的出现让它从"能省一步"变成了"不改就错"）：
		/// 原生组件的类型身份可以由 RTTI 得到——`typeid(*comp)` 就是它的真实类。
		/// 但 `ManagedComponent` 是**一个 C++ 类服务 N 个托管脚本类型**（`Player` /
		/// `Enemy` / `Bullet`… 在 C++ 侧全是同一个 `ManagedComponent`）。
		/// 若下游仍用 `typeid(*comp)`：
		///   - 所有托管脚本会拿到同一个 typeId → `GameObject` 的组件键塌进一个桶，
		///     同一个对象上挂两个不同脚本时后者被静默丢弃；
		///   - `.scene` 里托管组件的 `type` 会写成 `"ManagedComponent"`，
		///     丢失真正的脚本类型 → 重开场景后脚本全部变成基类，字段全丢；
		///   - 检查器会按 `ManagedComponent` 的字段集渲染，而不是脚本自己的 `[Export]`。
		///
		/// 默认实现返回 `TypeRegistry::Get(typeid(*this))`（对派生类自动正确，
		/// 因为 `typeid(*this)` 在虚函数里取的是动态类型）；`ManagedComponent`
		/// 覆写它返回脚本自己的 `TypeInfo`。**下游代码完全看不出差别**——
		/// 与 `FieldInfo::read/write` 访问器消掉"原生/托管"差异是同一个手法。
		virtual const TypeInfo* getTypeInfo() const;

		/// @brief 组件持久 ID（随 .scene 序列化，是 ComponentRef<T> 引用字段的寻址依据）
		uint64_t getUuid() const { return m_uuid; }
		/// @brief 直接设置组件 ID（仅引擎反序列化/索引维护使用；正常流程由构造函数随机分配）
		void setUuid(uint64_t uuid) { m_uuid = uuid; }

	private:
		// 只允许 GameObject 设置
		inline void setOwner(GameObject* owner) { m_owner = owner; }
		/// @brief 由 GameObject 在挂载时写入稳定类型 ID（幂等：已赋值则不再改）
		inline void setTypeId(uint32_t typeId) { m_typeId = typeId; }

	protected:
		// 内部：仅 System 通过 resetComponent 调用，用于系统注销后重置注册状态，
		// 使已存在组件在同类系统重新注册时能被 System::init 补扫认领。
		inline void setRegistered(bool registered) { m_isRegistered = registered; }

	protected:
		SHIT_META(({.displayName = "Owner", .readOnly = true}))
		GameObject* m_owner = nullptr; // 组件的拥有者
		SHIT_META(({.displayName = "Registered", .readOnly = true}))
		bool m_isRegistered = false;
		SHIT_META(Disable)
		uint64_t m_uuid = 0; ///< 持久 ID（构造时随机分配；0 仅在序列化前尚未赋值时短暂存在）
		SHIT_META(Disable)
		uint32_t m_typeId = 0; ///< 稳定类型 ID（挂载时由 GameObject 写入；见 TypeRegistry::typeIdOf）
	};
}
