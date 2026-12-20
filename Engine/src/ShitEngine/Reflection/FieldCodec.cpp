#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Reflection/FieldCodec.h"
#include "ShitEngine/Core/Core.h"
#include "ShitEngine/Math.h"

#include <cstring>

namespace Shit {
	namespace FieldCodec {

		using json = nlohmann::json;

		std::string_view NormalizeTypeName(std::string_view type) {
			constexpr std::string_view prefix = "Shit::";
			if (type.size() > prefix.size() && type.substr(0, prefix.size()) == prefix)
				return type.substr(prefix.size());
			return type;
		}

		namespace {

			/// 字段元数据中是否含有某类标记
			template <typename Pred>
			bool anyMeta(const FieldInfo& field, Pred pred) {
				for (const auto& m : field.meta) {
					if (pred(m)) return true;
				}
				return false;
			}

			/// @brief 按 JSON 的**形状**推断一个 `FieldValue`（容器/结构体元素的兜底路径）
			///
			/// 只在调用方**没有**元素 kind 时使用（`FromJson(FieldKind, json)` 那条）。
			/// 数字一律给 `Int64`：整数值无损，浮点可由 `FieldValueToNative` 的宽容
			/// 转换落进 float 字段（与旧存档宽容策略一致）。真正精确的容器解析走
			/// `FieldInfo` 版本的重载（它知道 `elementKind`）。
			FieldValue InferFieldValueFromShape(const nlohmann::json& j) {
				if (j.is_null())            return FieldValue{};
				if (j.is_boolean())         return FieldValue::MakeBool(j.get<bool>());
				if (j.is_string())          return FieldValue::MakeString(j.get<std::string>());
				if (j.is_number_unsigned()) return FieldValue::MakeUInt64(j.get<std::uint64_t>());
				if (j.is_number_integer())  return FieldValue::MakeInt64(j.get<std::int64_t>());
				if (j.is_number_float())    return FieldValue::MakeDouble(j.get<double>());
				if (j.is_array()) {
					std::vector<FieldValue> items;
					items.reserve(j.size());
					for (const auto& e : j) {
						FieldValue ev = InferFieldValueFromShape(e);
						if (ev.kind == FieldKind::Unknown) return FieldValue{};
						items.push_back(std::move(ev));
					}
					return FieldValue::MakeContainer(std::move(items));
				}
				if (j.is_object()) {
					std::vector<StructField> members;
					members.reserve(j.size());
					for (const auto& [key, val] : j.items()) {
						FieldValue mv = InferFieldValueFromShape(val);
						if (mv.kind == FieldKind::Unknown) continue;
						StructField sf;
						sf.name  = key;
						sf.value = std::move(mv);
						members.push_back(std::move(sf));
					}
					return FieldValue::MakeStruct(std::move(members));
				}
				return FieldValue{};
			}

		} // namespace

		// ═══════════════════════════════════════════════════════════
		// FieldValue ↔ JSON
		// ═══════════════════════════════════════════════════════════

		json ToJson(const FieldValue& value) {
			switch (value.kind) {
			case FieldKind::Bool:   return json(value.b);
			case FieldKind::Int32:  return json(static_cast<std::int32_t>(value.i));
			case FieldKind::Int64:  return json(static_cast<std::int64_t>(value.i));
			case FieldKind::UInt32: return json(static_cast<std::uint32_t>(value.i));
			case FieldKind::UInt64: return json(static_cast<std::uint64_t>(value.i));
			case FieldKind::Float:  return json(static_cast<float>(value.d));
			case FieldKind::Double: return json(value.d);
			case FieldKind::String: return json(value.str);
			case FieldKind::AssetRef:
				// 载荷就是路径字符串（1.7 的取舍：先立语义，GUID 化时再换实现）
				return json(value.str);
			case FieldKind::Vector2: {
				const auto& v = value.vec2;
				return json({ v.x, v.y });
			}
			case FieldKind::Color: {
				// Color 是 4×uint8_t（Core.h），不是 glm::vec4——按 16 字节读写会越界
				const auto& c = value.color;
				return json({ c.red, c.green, c.blue, c.alpha });
			}
			case FieldKind::Rect: {
				const auto& r = value.rect;
				return json({ r.x, r.y, r.w, r.h });
			}
			case FieldKind::Enum:
				// 枚举落盘为整数（与 Phase 1.4 之前一致：底层 4 字节按 int32 往返）
				return json(static_cast<std::int32_t>(value.i));
			case FieldKind::ComponentRef:
				// 引用字段存目标组件 UUID（uint64，JSON 里是数字）
				return json(static_cast<std::uint64_t>(value.i));
			case FieldKind::Container: {
				// 容器落盘为 JSON 数组，逐元素递归（嵌套容器自然是嵌套数组）
				json arr = json::array();
				for (const auto& e : value.elements) {
					json item = ToJson(e);
					if (item.is_null()) {
						// 元素不可表示（理论上 FieldKindOf 已排除）：跳过而不是写 null。
						// 写 null 会让 FromJson 那边多一条"null 元素"的解析分支，
						// 而这条分支永远不可能被合法数据触发。
						continue;
					}
					arr.push_back(std::move(item));
				}
				return arr;
			}
			case FieldKind::Struct: {
				// 聚合体落盘为 JSON 对象，键 = 成员名，值递归。
				// 顺序由 members 决定（= TypeInfo::fields 顺序），save→load→save 稳定
				json obj = json::object();
				for (const auto& m : value.members) {
					json item = ToJson(m.value);
					if (!item.is_null()) obj[m.name] = std::move(item);
				}
				return obj;
			}
			case FieldKind::Unknown:
				break;
			}
			return json();
		}

		FieldValue FromJson(FieldKind kind, const json& j) {
			if (j.is_null()) return FieldValue{};

			switch (kind) {
			case FieldKind::Bool:
				if (!j.is_boolean()) return FieldValue{};
				return FieldValue::MakeBool(j.get<bool>());

			case FieldKind::Int32:
				if (!j.is_number()) return FieldValue{};
				return FieldValue::MakeInt32(j.get<std::int32_t>());

			case FieldKind::Int64:
				if (!j.is_number()) return FieldValue{};
				return FieldValue::MakeInt64(j.get<std::int64_t>());

			case FieldKind::UInt32:
				if (!j.is_number()) return FieldValue{};
				return FieldValue::MakeUInt32(j.get<std::uint32_t>());

			case FieldKind::UInt64:
				if (!j.is_number()) return FieldValue{};
				return FieldValue::MakeUInt64(j.get<std::uint64_t>());

			case FieldKind::Float:
				if (!j.is_number()) return FieldValue{};
				return FieldValue::MakeFloat(j.get<float>());

			case FieldKind::Double:
				if (!j.is_number()) return FieldValue{};
				return FieldValue::MakeDouble(j.get<double>());

			case FieldKind::String:
				if (!j.is_string()) return FieldValue{};
				return FieldValue::MakeString(j.get<std::string>());

			case FieldKind::AssetRef:
				// 与 String 同一形状；值里不带 AssetRef 标记（见 ReadRawValue 说明）。
				// 旧存档/手写 JSON 里的普通字符串也能载入资产字段——这是刻意的宽容：
				// 1.7 之前它们本就是这个形状。
				if (!j.is_string()) return FieldValue{};
				return FieldValue::MakeString(j.get<std::string>());

			case FieldKind::Vector2:
				if (!j.is_array() || j.size() < 2 || !j[0].is_number() || !j[1].is_number())
					return FieldValue{};
				return FieldValue::MakeVector2(Vector2{ j[0].get<float>(), j[1].get<float>() });

			case FieldKind::Color:
				if (!j.is_array() || j.size() < 4) return FieldValue{};
				for (int i = 0; i < 4; ++i) {
					if (!j[i].is_number()) return FieldValue{};
				}
				return FieldValue::MakeColor(Color{
					j[0].get<std::uint8_t>(), j[1].get<std::uint8_t>(),
					j[2].get<std::uint8_t>(), j[3].get<std::uint8_t>() });

			case FieldKind::Rect:
				if (!j.is_array() || j.size() < 4) return FieldValue{};
				for (int i = 0; i < 4; ++i) {
					if (!j[i].is_number()) return FieldValue{};
				}
				return FieldValue::MakeRect(Rect{
					j[0].get<float>(), j[1].get<float>(),
					j[2].get<float>(), j[3].get<float>() });

			case FieldKind::Enum:
				if (!j.is_number()) return FieldValue{};
				return FieldValue::MakeEnum(j.get<std::int64_t>());

			case FieldKind::ComponentRef:
				if (!j.is_number()) return FieldValue{};
				return FieldValue::MakeComponentRef(j.get<std::uint64_t>());

			case FieldKind::Container: {
				// 元素类型不可从 `j` 单独得知（该入口只有 kind），因此这里只做
				// "形状推断"：数组元素若是对象 → Struct，是数组 → 嵌套 Container，
				// 是字符串 → String，是布尔 → Bool，是数字 → **Int64**（保守：
				// 整数值无损，浮点由下游 `FieldValueToNative` 宽容转换）。
				//
				// 真正的类型化解析走 `FromJson<elementKind>` 那条重载（见下），
				// 它由字段的 `elementKind`/`elementTypeName` 决定——容器字段的
				// 编解码必须走那条，本分支只服务"只拿到 kind"的调用方。
				if (!j.is_array()) return FieldValue{};
				std::vector<FieldValue> items;
				items.reserve(j.size());
				for (const auto& e : j) {
					FieldValue ev = InferFieldValueFromShape(e);
					if (ev.kind == FieldKind::Unknown) return FieldValue{};
					items.push_back(std::move(ev));
				}
				return FieldValue::MakeContainer(std::move(items));
			}

			case FieldKind::Struct: {
				if (!j.is_object()) return FieldValue{};
				std::vector<StructField> members;
				members.reserve(j.size());
				for (const auto& [key, val] : j.items()) {
					FieldValue mv = InferFieldValueFromShape(val);
					if (mv.kind == FieldKind::Unknown) continue;   // 未知成员跳过（前向兼容）
					StructField sf;
					sf.name  = key;
					sf.value = std::move(mv);
					members.push_back(std::move(sf));
				}
				return FieldValue::MakeStruct(std::move(members));
			}

			case FieldKind::Unknown:
				break;
			}
			return FieldValue{};
		}

		// ═══════════════════════════════════════════════════════════
		// 字段级
		// ═══════════════════════════════════════════════════════════

		bool ShouldSerialize(const FieldInfo& field) {
			const bool readOnly = anyMeta(field, [](const FieldMeta& m) { return m.readOnly; });
			if (!readOnly) return true;
			// readOnly 字段默认不落盘，但显式标 serializeAlways 的载体字段豁免
			return anyMeta(field, [](const FieldMeta& m) { return m.serializeAlways; });
		}

		json ToJson(const FieldInfo& field, const void* obj) {
			if (!obj) return json();
			// 字段声明为组件引用但 kind 没推导出来时，按 ComponentRef 处理：
			// `refType` 是扫描器显式标记的，比类型名猜测可靠。
			const FieldKind kind = (field.effectiveKind() == FieldKind::Unknown && field.isReference())
				? FieldKind::ComponentRef
				: field.effectiveKind();
			if (kind == FieldKind::Unknown) return json();

			const FieldValue v = field.ReadValue(obj);
			if (v.kind == FieldKind::Unknown) return json();
			return ToJson(v);
		}

		bool FromJson(const FieldInfo& field, void* obj, const json& j) {
			if (!obj || j.is_null()) return false;

			const FieldKind kind = (field.effectiveKind() == FieldKind::Unknown && field.isReference())
				? FieldKind::ComponentRef
				: field.effectiveKind();
			if (kind == FieldKind::Unknown) return false;

			const FieldValue v = FromJson(kind, j);
			if (v.kind == FieldKind::Unknown) return false;
			return field.WriteValue(obj, v);
		}

		// ═══════════════════════════════════════════════════════════
		// 属性级（Phase 1.4：删除 Prefab 的第二份类型白名单）
		// ═══════════════════════════════════════════════════════════

		json ToJson(const PropertyInfo& prop, void* obj) {
			// 只读属性不落盘：值无法恢复，存进去只会造成"看起来存了"的假象
			if (!prop.getter || !prop.setter) return json();
			if (!obj) return json();
			if (prop.kind == FieldKind::Unknown) return json();

			const void* slot = prop.getter(obj);
			if (!slot) return json();

			const FieldValue v = ReadRawValue(slot, prop.kind);
			if (v.kind == FieldKind::Unknown) return json();
			return ToJson(v);
		}

		bool FromJson(const PropertyInfo& prop, void* obj, const json& j) {
			if (!prop.setter || !obj || j.is_null()) return false;
			if (prop.kind == FieldKind::Unknown) return false;

			const FieldValue v = FromJson(prop.kind, j);
			if (v.kind == FieldKind::Unknown) return false;

			// setter 契约是「接收指向真实类型对象的指针」：临时量由 WithRawValue 构造
			return WithRawValue(prop.kind, v, [&prop, obj](const void* p) {
				prop.setter(obj, p);
			});
		}

	} // namespace FieldCodec
} // namespace Shit
