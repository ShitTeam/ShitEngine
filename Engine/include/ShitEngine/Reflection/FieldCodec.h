#pragma once

#include "ShitEngine/Core/Core.h"
#include "ShitEngine/Reflection/TypeInfo.h"

#include <nlohmann/json.hpp>

#include <string_view>

namespace Shit {

	/**
	 * @brief 反射字段 ↔ JSON 的唯一编解码入口
	 *
	 * 背景（为什么必须只有一份）：此前「字段类型 → JSON」的白名单被复制了两遍——
	 *   - `GameObject/Prefab.cpp` 的 `fieldToJson` / `fieldFromJson`（逐分支 size 守卫）
	 *   - `Scene/SceneSerializer.cpp` 的 `serializeFieldValue` / `deserializeFieldValue`
	 *     （同样的白名单，但用 try/catch 兜底）
	 * 两份的容错策略已经不一致（前者返回 false 跳过，后者吞异常返回 null），
	 * 新增一个字段类型时极易只改一处，导致「组件能存、系统不能存」这类静默丢数据。
	 *
	 * 本模块把类型分派收敛到一处，并统一三条硬约束：
	 *   1. **宽度守卫**：标称类型与实际字节数不符时一律不读写。libclang 解析失败的
	 *      模板字段（std::vector 等）会退化成 typeName="int" 但 size=24，按 4 字节
	 *      读写会直接损坏堆（审计 S3）。
	 *   2. **异常不外泄**：JSON 类型不匹配时返回 false / null，绝不抛 nlohmann 异常
	 *      ——`.scene` 头注释承诺「仅跳过对应对象，不抛异常」，异常穿透会让编辑器
	 *      std::terminate（审计 S8）。
	 *   3. **读写严格对称**：任何 read 能产出的形状，write 都能吃回去；反之亦然。
	 *
	 * ── Phase 1.4 之后的分层 ──
	 *
	 * 类型分派从「比 typeName 字符串」改成了「查 `FieldInfo::kind`」：
	 *
	 *     字段/属性 ──(read/write 访问器)──> FieldValue ──(FieldCodec)──> JSON
	 *
	 * `kind` 在 C++ 侧由编译器从成员类型推导（`FieldKindOf<T>()`，零字符串），
	 * 在 C# 侧由 `[Export]` 的 CLR 类型映射到同一枚举。于是本模块**完全不需要
	 * 知道字段是原生还是托管**——这就是 Phase 3 的 C# 字段无需改动序列化层的原因。
	 *
	 * 旧的 `ToJson(field, obj)` / `FromJson(field, obj, j)` 签名保留不变，
	 * 内部改为 `field.ReadValue(obj)` → `ToJson(FieldValue)`，因此调用方零改动。
	 */
	namespace FieldCodec {

		/// @brief 去掉类型名的命名空间前缀（引擎头内为 "Vector2"，插件/脚本为 "Shit::Vector2"）
		SHIT_API std::string_view NormalizeTypeName(std::string_view type);

		// ═══════════════════════════════════════════════════
		// FieldValue ↔ JSON（中立层；托管字段也走这里）
		// ═══════════════════════════════════════════════════

		/**
		 * @brief `FieldValue` → JSON
		 * @return 无法表示时返回 null（`FieldKind::Unknown` 恒为 null）
		 */
		SHIT_API nlohmann::json ToJson(const FieldValue& value);

		/**
		 * @brief JSON → `FieldValue`（按 `kind` 校验形状）
		 * @param kind 目标字段的语义类别
		 * @return 形状不匹配时返回 `Unknown` 的 `FieldValue`（调用方据此拒绝写入）
		 *
		 * 不抛 nlohmann 异常：`j.get<T>()` 在类型不符时会抛，这里全部先用
		 * `is_number()` / `is_string()` 判定。
		 */
		SHIT_API FieldValue FromJson(FieldKind kind, const nlohmann::json& j);

		// ═══════════════════════════════════════════════════
		// 字段级便捷入口（等价于 ReadValue/WriteValue + 上面的转换）
		// ═══════════════════════════════════════════════════

		/**
		 * @brief 字段值 → JSON
		 * @return 无法表示时返回 null（调用方据此跳过该字段）
		 */
		SHIT_API nlohmann::json ToJson(const FieldInfo& field, const void* obj);

		/**
		 * @brief JSON → 字段值（就地写入）
		 * @return 类型不匹配 / 不支持时返回 false（调用方据此告警并跳过该字段）
		 *         ——字段内容保持不变
		 */
		SHIT_API bool FromJson(const FieldInfo& field, void* obj, const nlohmann::json& j);

		// ═══════════════════════════════════════════════════
		// 属性级便捷入口（Phase 1.4 新增；删除 Prefab 的第二份白名单）
		// ═══════════════════════════════════════════════════

		/**
		 * @brief 属性值 → JSON（经 getter 取线程局部槽位）
		 * @return 只读/无 getter/类型不支持时返回 null
		 *
		 * 只读属性（无 setter）返回 null：值无法在加载时恢复，写进存档只会
		 * 造成「看起来存了但读不回来」的假象。这与 Phase 1.4 之前一致。
		 */
		SHIT_API nlohmann::json ToJson(const PropertyInfo& prop, void* obj);

		/**
		 * @brief JSON → 属性值（经 setter 写回）
		 * @return 无 setter / 类型不匹配时返回 false
		 */
		SHIT_API bool FromJson(const PropertyInfo& prop, void* obj, const nlohmann::json& j);

		/**
		 * @brief 该字段是否应写入存档
		 *
		 * `readOnly` 的语义只是「编辑器不可编辑」，**不决定是否落盘**；
		 * 序列化载体字段（Tilemap::m_gridData 等）需同时带
		 * `SHIT_META(({.readOnly = true, .serializeAlways = true}))`。
		 */
		SHIT_API bool ShouldSerialize(const FieldInfo& field);

	} // namespace FieldCodec

} // namespace Shit
