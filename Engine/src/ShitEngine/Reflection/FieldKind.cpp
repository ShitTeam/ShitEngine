#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Reflection/FieldKind.h"

#include <array>

namespace Shit {

	namespace {

		/// @brief 去掉类型名的命名空间前缀（"Shit::Vector2" → "Vector2"）
		std::string_view StripNamespace(std::string_view type) {
			// 只剥引擎自己的前缀：`std::string` 必须保留 "std::"，
			// 否则和裸 "string" 无法区分（虽然引擎不用裸 string，但不留隐患）。
			constexpr std::string_view kShit = "Shit::";
			if (type.size() > kShit.size() && type.substr(0, kShit.size()) == kShit)
				return type.substr(kShit.size());
			return type;
		}

	} // namespace

	std::string_view FieldKindName(FieldKind kind) {
		switch (kind) {
		case FieldKind::Bool:         return "Bool";
		case FieldKind::Int32:        return "Int32";
		case FieldKind::Int64:        return "Int64";
		case FieldKind::UInt32:       return "UInt32";
		case FieldKind::UInt64:       return "UInt64";
		case FieldKind::Float:        return "Float";
		case FieldKind::Double:       return "Double";
		case FieldKind::String:       return "String";
		case FieldKind::Vector2:      return "Vector2";
		case FieldKind::Color:        return "Color";
		case FieldKind::Rect:         return "Rect";
		case FieldKind::Enum:         return "Enum";
		case FieldKind::ComponentRef: return "ComponentRef";
		case FieldKind::AssetRef:     return "AssetRef";
		case FieldKind::Container:    return "Container";
		case FieldKind::Struct:       return "Struct";
		case FieldKind::Unknown:      return "Unknown";
		}
		return "Unknown";
	}

	std::string_view AssetTypeName(AssetType type) {
		switch (type) {
		case AssetType::Any:       return "Any";
		case AssetType::Texture:   return "Texture";
		case AssetType::Audio:     return "Audio";
		case AssetType::Font:      return "Font";
		case AssetType::Animation: return "Animation";
		case AssetType::Scene:     return "Scene";
		case AssetType::Prefab:    return "Prefab";
		case AssetType::None:      break;
		}
		return "None";
	}

	std::string_view AssetTypeSuffixes(AssetType type) {
		switch (type) {
		case AssetType::Texture:   return "png,jpg,jpeg,bmp,webp,gif";
		case AssetType::Audio:     return "wav,ogg,mp3,flac";
		case AssetType::Font:      return "ttf,otf,ttc";
		case AssetType::Animation: return "anim";
		case AssetType::Scene:     return "scene";
		case AssetType::Prefab:    return "prefab";
		case AssetType::Any:
		case AssetType::None:      break;
		}
		return "";
	}

	FieldKind FieldKindFromTypeName(std::string_view typeName, std::size_t size) {
		const std::string_view t = StripNamespace(typeName);

		// ── 认识的名字：必须宽度也对得上，否则视为不可信 ──
		// 这里的 size 守卫不是"防御性编程"，而是 AUDIT.md S3 的正面对抗：
		// libclang 解析模板失败时会把 std::vector<T> 的拼写退化成 "int" 且
		// 报 size=4，真 vector 是 24 字节。名字看起来认识，宽度一票否决。
		auto exact = [size](FieldKind k) { return size == FieldKindSize(k) ? k : FieldKind::Unknown; };

		if (t == "bool")        return exact(FieldKind::Bool);
		if (t == "float")       return exact(FieldKind::Float);
		if (t == "double")      return exact(FieldKind::Double);
		if (t == "std::string") return exact(FieldKind::String);
		if (t == "Vector2")     return exact(FieldKind::Vector2);
		if (t == "Color")       return exact(FieldKind::Color);
		if (t == "Rect")        return exact(FieldKind::Rect);

		// 整型：按拼写定符号性，按宽度定 32/64
		if (t == "int" || t == "int32_t" || t == "std::int32_t")
			return exact(FieldKind::Int32);
		if (t == "long" || t == "long long" || t == "int64_t" || t == "std::int64_t")
			return size == 8 ? FieldKind::Int64
			                 : (size == 4 ? FieldKind::Int32 : FieldKind::Unknown);
		if (t == "size_t" || t == "std::size_t")
			return exact(FieldKind::UInt64);
		if (t == "unsigned int" || t == "uint32_t" || t == "std::uint32_t")
			return exact(FieldKind::UInt32);
		if (t == "unsigned long" || t == "unsigned long long"
			|| t == "uint64_t" || t == "std::uint64_t")
			return size == 8 ? FieldKind::UInt64
			                 : (size == 4 ? FieldKind::UInt32 : FieldKind::Unknown);

		// 组件引用：类型名形如 "ComponentRef<RigidBody2D>"
		if (t.rfind("ComponentRef<", 0) == 0)
			return exact(FieldKind::ComponentRef);

		// ── 不认识的名字：4 字节兜底当枚举 ──
		// 与 Phase 1.4 之前完全一致（旧实现末尾就是"未知 4 字节按 int32 往返"）。
		// 8 字节未知类型保持 Unknown——那可能是 std::vector（24）以外的任何东西，
		// 按 int64 写回没有任何依据。
		if (size == sizeof(std::int32_t)) return FieldKind::Enum;

		return FieldKind::Unknown;
	}

	FieldKind PropertyKindFromTypeName(std::string_view typeName) {
		const std::string_view t = StripNamespace(typeName);

		// 白名单式判定：只认引擎确知宽度的类型。属性值在 getter 的线程局部槽位里，
		// 没有 size 可以交叉验证，因此**绝不**对不认识的名字做 4 字节兜底。
		if (t == "bool")                          return FieldKind::Bool;
		if (t == "float")                         return FieldKind::Float;
		if (t == "double")                        return FieldKind::Double;
		if (t == "std::string")                   return FieldKind::String;
		if (t == "Vector2")                       return FieldKind::Vector2;
		if (t == "Color")                         return FieldKind::Color;
		if (t == "Rect")                          return FieldKind::Rect;
		if (t == "int" || t == "int32_t" || t == "std::int32_t")
			return FieldKind::Int32;
		if (t == "long long" || t == "int64_t" || t == "std::int64_t")
			return FieldKind::Int64;
		if (t == "long")                          return sizeof(long) == 8 ? FieldKind::Int64 : FieldKind::Int32;
		if (t == "size_t" || t == "std::size_t")   return FieldKind::UInt64;
		if (t == "unsigned int" || t == "uint32_t" || t == "std::uint32_t")
			return FieldKind::UInt32;
		if (t == "unsigned long long" || t == "uint64_t" || t == "std::uint64_t")
			return FieldKind::UInt64;
		if (t == "unsigned long")
			return sizeof(unsigned long) == 8 ? FieldKind::UInt64 : FieldKind::UInt32;

		return FieldKind::Unknown;
	}

	std::pair<FieldReadFn, FieldWriteFn>
	MakeRawFieldAccessors(std::size_t offset, std::size_t size, FieldKind kind) {
		// 宽度守卫：kind 是猜的，size 是真的。不符就不提供访问器，
		// 字段降级为"不可编解码"，而不是按错误的宽度读写。
		if (kind == FieldKind::Unknown) return {nullptr, nullptr};
		// 容器与结构体**没有定长裸内存表示**（FieldKindSize 返回 0），
		// 因此这一路永远拿不到访问器。这不是遗漏：`std::vector` 必须真构造/
		// 真赋值，memcpy 会双重释放。容器的访问器由 TypeInfoBuilder 的成员
		// 指针路径安装（那里有完整类型信息）。
		if (kind == FieldKind::Container || kind == FieldKind::Struct)
			return {nullptr, nullptr};
		if (size != FieldKindSize(kind)) return {nullptr, nullptr};

		// 两种访问器都只捕获 offset，**故意不捕获 FieldInfo 指针**：
		// 注册表的 TypeInfo 在就地更新时会被 move 赋值，FieldInfo 的地址可能变，
		// 捕获 offset（一个整数）则永远稳定。
		FieldReadFn reader = [offset, kind](const void* obj) -> FieldValue {
			const char* p = static_cast<const char*>(obj) + offset;
			return ReadRawValue(p, kind);
		};

		FieldWriteFn writer = [offset, kind](void* obj, const FieldValue& v) -> bool {
			char* p = static_cast<char*>(obj) + offset;
			return WriteRawValue(p, kind, v);
		};

		return {std::move(reader), std::move(writer)};
	}

	FieldValue ReadRawValue(const void* p, FieldKind kind) {
		if (!p) return FieldValue{};
		switch (kind) {
		case FieldKind::Bool: {
			bool v = false;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeBool(v);
		}
		case FieldKind::Int32: {
			std::int32_t v = 0;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeInt32(v);
		}
		case FieldKind::Int64: {
			std::int64_t v = 0;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeInt64(v);
		}
		case FieldKind::UInt32: {
			std::uint32_t v = 0;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeUInt32(v);
		}
		case FieldKind::UInt64: {
			std::uint64_t v = 0;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeUInt64(v);
		}
		case FieldKind::Float: {
			float v = 0.0f;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeFloat(v);
		}
		case FieldKind::Double: {
			double v = 0.0;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeDouble(v);
		}
		case FieldKind::String:
			// std::string 非平凡，必须真构造（memcpy 会双重释放）
			return FieldValue::MakeString(*static_cast<const std::string*>(p));
		case FieldKind::AssetRef:
			// 载荷与 String 完全相同，且 `FieldValue::kind` 也**返回 String**。
			// 刻意不在值里打 AssetRef 标记：`FieldValue` 是"值"，AssetRef 是"字段
			// 语义"，后者已由 `FieldInfo::kind` / `FieldMeta::assetType` 承载。
			// 若值里也标记，`FieldValueToNative<std::string>`（只认 String）会把这
			// 类字段的写回全部拒绝——读得出写不回，是比不标记严重得多的缺陷。
			return FieldValue::MakeString(*static_cast<const std::string*>(p));
		case FieldKind::Vector2: {
			Vector2 v{};
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeVector2(v);
		}
		case FieldKind::Color: {
			Color v{};
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeColor(v);
		}
		case FieldKind::Rect: {
			Rect v{};
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeRect(v);
		}
		case FieldKind::Enum: {
			// 枚举底层宽度按 int32 处理：扫描器报告的枚举 size 恒为 4
			// （C++ 枚举默认底层类型就是 int）。8 字节枚举在引擎里不存在。
			std::int32_t v = 0;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeEnum(v);
		}
		case FieldKind::ComponentRef: {
			std::uint64_t v = 0;
			std::memcpy(&v, p, sizeof(v));
			return FieldValue::MakeComponentRef(v);
		}
		case FieldKind::Unknown:
		case FieldKind::Container:   // 无定长裸表示，见 MakeRawFieldAccessors
		case FieldKind::Struct:
			break;
		}
		return FieldValue{};
	}

	bool WriteRawValue(void* p, FieldKind kind, const FieldValue& v) {
		if (!p) return false;

		// 数值类接受任何数值来源（旧存档宽容）；容器/字符串类要求 kind 严格匹配。
		// 与 FieldValueToNative 的宽容策略保持一致，两处不能有分歧。
		switch (kind) {
		case FieldKind::Bool: {
			if (!v.isNumeric()) return false;
			const bool tmp = v.asInt64() != 0;
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::Int32: {
			if (!v.isNumeric()) return false;
			const std::int32_t tmp = static_cast<std::int32_t>(v.asInt64());
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::Int64: {
			if (!v.isNumeric()) return false;
			const std::int64_t tmp = v.asInt64();
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::UInt32: {
			if (!v.isNumeric()) return false;
			const std::uint32_t tmp = static_cast<std::uint32_t>(v.asUInt64());
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::UInt64: {
			if (!v.isNumeric()) return false;
			const std::uint64_t tmp = v.asUInt64();
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::Float: {
			if (!v.isNumeric()) return false;
			const float tmp = static_cast<float>(v.asDouble());
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::Double: {
			if (!v.isNumeric()) return false;
			const double tmp = v.asDouble();
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::String: {
			// 非平凡类型：必须真赋值（memcpy 会泄漏原缓冲区且是 UB）
			if (v.kind != FieldKind::String) return false;
			*static_cast<std::string*>(p) = v.str;
			return true;
		}
		case FieldKind::AssetRef: {
			// 与 String 同一条路径（载荷就是 std::string）。接受来自 String 的值：
			// `FieldValue::kind` 里没有 AssetRef（见 ReadRawValue 的说明），
			// 若这里要求 v.kind == AssetRef 则永远写不进去。
			if (v.kind != FieldKind::String) return false;
			*static_cast<std::string*>(p) = v.str;
			return true;
		}
		case FieldKind::Vector2: {
			if (v.kind != FieldKind::Vector2) return false;
			*static_cast<Vector2*>(p) = v.vec2;
			return true;
		}
		case FieldKind::Color: {
			if (v.kind != FieldKind::Color) return false;
			*static_cast<Color*>(p) = v.color;
			return true;
		}
		case FieldKind::Rect: {
			if (v.kind != FieldKind::Rect) return false;
			*static_cast<Rect*>(p) = v.rect;
			return true;
		}
		case FieldKind::Enum: {
			if (!v.isNumeric()) return false;
			const std::int32_t tmp = static_cast<std::int32_t>(v.asInt64());
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::ComponentRef: {
			if (!v.isNumeric()) return false;
			const std::uint64_t tmp = v.asUInt64();
			std::memcpy(p, &tmp, sizeof(tmp));
			return true;
		}
		case FieldKind::Unknown:
		case FieldKind::Container:   // 无定长裸表示，见 MakeRawFieldAccessors
		case FieldKind::Struct:
			break;
		}
		return false;
	}

	bool WithRawValue(FieldKind kind, const FieldValue& v,
	                  const std::function<void(const void*)>& fn) {
		if (!fn) return false;

		switch (kind) {
		case FieldKind::Bool: {
			const bool tmp = v.asInt64() != 0;
			fn(&tmp);
			return true;
		}
		case FieldKind::Int32: {
			const std::int32_t tmp = static_cast<std::int32_t>(v.asInt64());
			fn(&tmp);
			return true;
		}
		case FieldKind::Int64: {
			const std::int64_t tmp = v.asInt64();
			fn(&tmp);
			return true;
		}
		case FieldKind::UInt32: {
			const std::uint32_t tmp = static_cast<std::uint32_t>(v.asUInt64());
			fn(&tmp);
			return true;
		}
		case FieldKind::UInt64: {
			const std::uint64_t tmp = v.asUInt64();
			fn(&tmp);
			return true;
		}
		case FieldKind::Float: {
			const float tmp = static_cast<float>(v.asDouble());
			fn(&tmp);
			return true;
		}
		case FieldKind::Double: {
			const double tmp = v.asDouble();
			fn(&tmp);
			return true;
		}
		case FieldKind::String: {
			// 非平凡类型：临时量必须真构造，不能用 memcpy 拼
			if (v.kind != FieldKind::String) return false;
			const std::string tmp = v.str;
			fn(&tmp);
			return true;
		}
		case FieldKind::AssetRef: {
			// 与 String 同一形状（见 WriteRawValue 的说明）
			if (v.kind != FieldKind::String) return false;
			const std::string tmp = v.str;
			fn(&tmp);
			return true;
		}
		case FieldKind::Vector2: {
			if (v.kind != FieldKind::Vector2) return false;
			const Vector2 tmp = v.vec2;
			fn(&tmp);
			return true;
		}
		case FieldKind::Color: {
			if (v.kind != FieldKind::Color) return false;
			const Color tmp = v.color;
			fn(&tmp);
			return true;
		}
		case FieldKind::Rect: {
			if (v.kind != FieldKind::Rect) return false;
			const Rect tmp = v.rect;
			fn(&tmp);
			return true;
		}
		case FieldKind::Enum: {
			const std::int32_t tmp = static_cast<std::int32_t>(v.asInt64());
			fn(&tmp);
			return true;
		}
		case FieldKind::ComponentRef: {
			const std::uint64_t tmp = v.asUInt64();
			fn(&tmp);
			return true;
		}
		case FieldKind::Unknown:
		case FieldKind::Container:   // 无定长裸表示，见 MakeRawFieldAccessors
		case FieldKind::Struct:
			break;
		}
		return false;
	}

} // namespace Shit
