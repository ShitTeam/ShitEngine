#pragma once

#include "ShitEngine/Core/Core.h"
#include "ShitEngine/Math.h"
#include "ShitEngine/GameObject/ComponentRef.h"

#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <vector>

namespace Shit {
	// 前向声明：`FieldValue` 里放 `std::vector<StructField>`，而 `StructField`
	// 里按值放 `FieldValue`——两者互相引用，必须先声明、后互相补全。
	// C++17 起 `std::vector` 明确允许不完整元素类型，因此这个顺序是合法的。
	struct FieldValue;
	struct StructField;

	// ═══════════════════════════════════════════════════════════
	// 反射类型检测（编译期，零 Scanner 改动）
	// ═══════════════════════════════════════════════════════════

	/**
	 * @brief 判断 `T` 是否是「带反射注解的结构体」
	 *
	 * 为什么需要它：`FieldKindOf<T>()` 必须在编译期决定「类类型成员」是
	 * `Struct`（可序列化的嵌套聚合）还是 `Unknown`（不透明类型，如 `Sprite`）。
	 * 注解是**属性**，编译期看不见，无法直接检测 `SHIT_REFLECT`。
	 *
	 * 解法：`SHIT_REFLECT_BODY(Type)` 除了 friend 声明外，再定义一个
	 * **hidden friend**（只能经 ADL 找到的函数）。ADL 找得到 ⇔ 该类型用了
	 * `SHIT_REFLECT_BODY` ⇔ 它是反射类型。这样：
	 *   - 扫描器一行不改，30 个已提交的 `.gen.h` 形态不变；
	 *   - 不透明类类型（`Sprite` / `SDL_FRect`）仍落到 `Unknown`，
	 *     行为与 Phase 1.4 之前完全一致——**不会因为"是个 class"就被误序列化**。
	 */
	template <typename T> struct IsReflectedImpl {
	private:
		template <typename U, typename = decltype(ShitReflectTag(static_cast<U*>(nullptr)))>
		static std::true_type probe(int);
		template <typename> static std::false_type probe(...);
	public:
		static constexpr bool value = decltype(probe<T>(0))::value;
	};

	/// @brief `T` 是否为反射类型（值语义：去掉 cv/ref）
	template <typename T>
	inline constexpr bool IsReflected =
		IsReflectedImpl<std::remove_cv_t<std::remove_reference_t<T>>>::value;

	// ═══════════════════════════════════════════════════════════
	// 容器特征（编译期）
	// ═══════════════════════════════════════════════════════════

	template <typename T> struct IsStdVector : std::false_type {};
	template <typename T, typename A> struct IsStdVector<std::vector<T, A>> : std::true_type {};

	/// @brief 取 `std::vector<T>` 的元素类型（非 vector 时为 void）
	template <typename T> struct StdVectorElement { using type = void; };
	template <typename T, typename A> struct StdVectorElement<std::vector<T, A>> { using type = T; };

	/**
	 * @brief 字段的**语义**类别（不是 C++ 类型）
	 *
	 * 为什么需要它（Phase 1.4，见 ARCHITECTURE_ROADMAP.md §3.2）：
	 *
	 * 此前「字段值 → JSON」「字段 → 检查器控件」两处都在比字符串——
	 * `field.typeName == "Vector2"`。这在纯 C++ 世界里勉强能用，因为 `typeName`
	 * 恰好就是编译器拼写；但它有两个致命问题：
	 *
	 *   1. **字符串是猜的**。libclang 解析模板失败时会把 `std::vector<int>` 的拼写
	 *      退化成 `"int"`（`AUDIT.md` S3），此时只有 `size` 还可信。任何"按名字
	 *      判断能不能按 4 字节读写"的代码都是靠运气。
	 *   2. **托管字段没有 C++ 类型**。`Player.cs` 里的 `float Speed` 在 C++ 侧
	 *      没有 `typeName` 可拼，只有一个来自 C# 的类型描述。C# 的 `float` 与
	 *      C++ 的 `float` 必须能映射到同一个 `FieldKind`，否则序列化/检查器要为
	 *      托管字段再写一遍全部分支。
	 *
	 * 所以：**`FieldKind` 是跨语言的字段契约**。C++ 侧由编译器从成员类型推导
	 * （`FieldKindOf<T>()`，零字符串），C# 侧由 `[Export]` 特性的 CLR 类型映射到
	 * 同一枚举。下游（`FieldCodec` / 检查器 / 撤销栈）只认 `FieldKind`，
	 * 从此不再需要知道 `typeName` 是什么。
	 *
	 * 注意 `Int32` / `Int64` / `UInt32` / `UInt64` 是**分开的**而不是统一成
	 * `Int`：`FieldKind` 同时是检查器控件选择器（1.8）和 JSON 输出宽度的依据，
	 * 而 `int` 与 `long long` 的 SpinBox 取值范围不同、写回宽度也不同。
	 */
	enum class FieldKind : std::uint8_t {
		Unknown = 0,   ///< 不可编解码（指针 / 不透明结构体 / 托管侧未声明）——一律跳过，不冒险读写
		Bool,
		Int32,
		Int64,
		UInt32,
		UInt64,
		Float,
		Double,
		String,
		Vector2,
		Color,
		Rect,
		Enum,          ///< 底层按 4 字节整数处理；枚举常量表在 `TypeInfo::enumValues`
		ComponentRef,  ///< `ComponentRef<T>`，值 = 目标组件 UUID（8 字节）
		AssetRef,      ///< 资产引用。**值形状与 `String` 完全相同**（今天存路径），见下
		Container,     ///< `std::vector<T>`，值 = 元素列表（`FieldValue::elements`），见下
		Struct,        ///< 可序列化聚合（`FieldValue::members`）；只作为容器元素出现
	};

	/**
	 * @brief 资产类型（`FieldMeta::assetType`；`None` = 普通字符串字段）
	 *
	 * 为什么需要它：此前"这个 string 字段是不是资产路径"只能靠**字段名关键字猜**——
	 * `Editor/pathfieldwidget.cpp` 的 `pathSpecForFieldName` 看名字里有没有
	 * texture/audio/font…。命名一变（`m_faceImage`）猜错，控件就从"拖拽 + 浏览"
	 * 退化成纯文本框。而且猜出来的语义**引擎侧看不见**，序列化/导出一概不知道
	 * 某个字符串其实指向包外资产（`AUDIT.md` D8：导出只改写顶层字符串字段，
	 * 载体里内嵌的 assetPath 全漏）。
	 *
	 * 现在由字段注解**显式声明**，命名自由、导出可枚举。
	 *
	 * 与 `FieldKind::AssetRef` 的关系：`assetType != None` 的 `std::string` 字段在
	 * 注册时被提升为 `FieldKind::AssetRef`。**两者的值形状是同一个 `std::string`**——
	 * 这是 1.7 的核心取舍：今天内部仍存路径，先把"这是一个资产引用"这个**语义**
	 * 立起来；将来做 GUID + `.meta` 资产数据库时只改 `ReadRawValue`/`WriteRawValue`
	 * 的实现，字段写法、注解、检查器、序列化格式**全都不用动**。
	 */
	enum class AssetType : std::uint8_t {
		None = 0,   ///< 普通字符串（不是资产引用）
		Any,        ///< 资产路径但类型不限（导出时不必按扩展名过滤）
		Texture,    ///< 图片（png/jpg/bmp/webp/gif）
		Audio,      ///< 音频（wav/ogg/mp3/flac）
		Font,       ///< 字体（ttf/otf/ttc）
		Animation,  ///< 动画剪辑（.anim）
		Scene,      ///< 场景（.scene）
		Prefab,     ///< 预置体（.prefab）
	};

	/// @brief `FieldKind` 的可读名（日志 / 诊断用；不是序列化格式，改它不影响存档）
	SHIT_API std::string_view FieldKindName(FieldKind kind);

	/// @brief `AssetType` 的可读名
	SHIT_API std::string_view AssetTypeName(AssetType type);

	/// @brief 资产类型的默认文件后缀（不含点；`None`/`Any` 返回空）
	SHIT_API std::string_view AssetTypeSuffixes(AssetType type);

	/**
	 * @brief 字段值的中立载体（不依赖宿主对象的内存布局）
	 *
	 * 为什么不是「传 `void*` + `size`」：托管字段的值根本不在 C++ 对象内存里——
	 * 它在 CLR 堆上，由 `GCHandle` 持有。要让同一套序列化/检查器代码服务两边，
	 * 取值与写值必须经过一个**与布局无关**的中间表示。这就是它。
	 *
	 * 数值统一走 64 位（`i` / `d`）：`FieldKind` 已经记录了真实宽度，访问器
	 * （`FieldInfo::read` / `write`）负责收窄，调用方不需要关心 `int` 还是
	 * `long long`。这省掉了一个 union 和随之而来的一整套"读错成员"的纪律。
	 */
	struct FieldValue {
		FieldKind   kind = FieldKind::Unknown;
		bool        b    = false;      ///< kind == Bool
		std::int64_t i   = 0;          ///< Int32/Int64/Enum/ComponentRef（有符号）与 UInt32/UInt64（无符号，见 asUInt64）
		double      d    = 0.0;        ///< Float / Double
		Vector2     vec2{ 0.0f, 0.0f };///< kind == Vector2
		Color       color{};           ///< kind == Color
		Rect        rect{};            ///< kind == Rect
		std::string str;               ///< kind == String / AssetRef
		/// @brief kind == Container：元素列表（元素的 kind 各自独立，可嵌套 Container）
		///
		/// 用 `std::vector<FieldValue>` 而不是"指向元素内存的指针"：容器元素的
		/// 真实类型只有 `TypeInfo` 知道，而 `FieldValue` 已经是布局无关的载体。
		/// 嵌套（`vector<vector<int>>`）由此天然成立——元素自己是 Container。
		std::vector<FieldValue> elements;
		/// @brief kind == Struct：成员列表（有序，顺序 = `TypeInfo::fields` 顺序）
		///
		/// 为什么要有它（容器元素是聚合体时必需）：`vector<AnimatorState>` 的每个
		/// 元素有多个不同类型的字段，`FieldValue` 的固定成员装不下。此前这类数据
		/// 只能塞进 JSON 字符串载体（`m_animatorData`），正是 1.6 要消灭的东西。
		///
		/// `StructField` 在此处仍是不完整类型——C++17 起 `std::vector` 明确允许
		/// 不完整元素类型，而 `StructField` 在 `FieldValue` 之后立刻定义，
		/// 因此在任何**使用**点（构造/遍历）它都已完整。
		std::vector<StructField> members;

		// ── 构造辅助 ─────────────────────────────────
		// **全部只在类内声明，定义在 `StructField` 之后（见文件末尾附近）。**
		//
		// 这不是风格问题，是标准要求：`FieldValue r;` 会实例化 `FieldValue`
		// 的隐式析构（异常清理时需要），而析构要销毁 `std::vector<StructField>`
		// 成员——libc++ 在 `__base_destruct_at_end` 里对不完整元素类型做指针
		// 算术/`sizeof`，直接报错：
		//   arithmetic on a pointer to an incomplete type 'Shit::StructField'
		//   invalid application of 'sizeof' to an incomplete type 'Shit::StructField'
		// C++17 允许 `vector<T>` 持有不完整 `T`，但前提是**引用任何成员之前
		// T 已完整**；把函数体写在类内的那一刻 `StructField` 还没定义。
		// libstdc++（MinGW/Linux）与 MSVC 恰好不实例化那条路径，所以只有 macOS 红。
		static FieldValue MakeBool(bool v);
		static FieldValue MakeInt32(std::int32_t v);
		static FieldValue MakeInt64(std::int64_t v);
		static FieldValue MakeUInt32(std::uint32_t v);
		static FieldValue MakeUInt64(std::uint64_t v);
		static FieldValue MakeFloat(float v);
		static FieldValue MakeDouble(double v);
		static FieldValue MakeString(std::string v);
		static FieldValue MakeVector2(Vector2 v);
		static FieldValue MakeColor(Color v);
		static FieldValue MakeRect(Rect v);
		static FieldValue MakeEnum(std::int64_t v);
		static FieldValue MakeComponentRef(std::uint64_t uuid);
		static FieldValue MakeContainer(std::vector<FieldValue> items);
		/// @brief 构造一个 `Struct` 值（定义在 `StructField` 之后，见文件末尾附近）
		static FieldValue MakeStruct(std::vector<StructField> fields);
		/// @brief 取名为 `name` 的结构体成员（找不到返回 nullptr）
		/// 定义在 `StructField` 之后（见文件末尾附近）——此处它还不完整。
		const FieldValue* member(std::string_view name) const;

		// ── 数值归类（写回时的宽容转换依据）────────────
		bool isIntegral() const {
			switch (kind) {
			case FieldKind::Bool:
			case FieldKind::Int32: case FieldKind::Int64:
			case FieldKind::UInt32: case FieldKind::UInt64:
			case FieldKind::Enum: case FieldKind::ComponentRef:
				return true;
			default:
				return false;
			}
		}
		bool isFloating() const { return kind == FieldKind::Float || kind == FieldKind::Double; }
		bool isNumeric()  const { return isIntegral() || isFloating(); }

		/// @brief 取整数值（Bool 取 0/1；浮点截断；非数值返回 0）
		std::int64_t asInt64() const {
			if (kind == FieldKind::Bool)     return b ? 1 : 0;
			if (isFloating())                return static_cast<std::int64_t>(d);
			return i;
		}
		std::uint64_t asUInt64() const { return static_cast<std::uint64_t>(asInt64()); }
		/// @brief 取浮点值（整数值提升；非数值返回 0）
		double asDouble() const {
			if (isFloating()) return d;
			return static_cast<double>(asInt64());
		}
	};

	/**
	 * @brief `FieldKind::Struct` 的一个成员（名字 + 值）
	 *
	 * 用「有序 `(name, FieldValue)` 列表」而不是 `map`：序列化顺序必须**确定**
	 * （`.scene` 的 save→load→save 要逐字节稳定，见 Plan 0 的组件排序决定），
	 * 而 `unordered_map` 的迭代顺序不稳定。顺序由 `TypeInfo::fields` 决定，
	 * 天然与注册顺序一致，diff 干净。
	 */
	struct StructField {
		std::string name;
		FieldValue  value;
	};

	/// @brief `FieldValue::member` 的定义（此处 `StructField` 已完整）
	inline const FieldValue* FieldValue::member(std::string_view name) const {
		for (const auto& m : members) {
			if (m.name == name) return &m.value;
		}
		return nullptr;
	}

	/// @brief `FieldValue::MakeStruct` 的定义（此处 `StructField` 已完整）
	inline FieldValue FieldValue::MakeStruct(std::vector<StructField> fields) {
		FieldValue r; r.kind = FieldKind::Struct; r.members = std::move(fields); return r;
	}

	// ── 其余构造辅助的定义：同样必须在 `StructField` 完整之后 ──────────────
	// 上面已说明原因：函数体一旦在此处之前出现，libc++ 会在 `FieldValue r;`
	// 处实例化析构链并报不完整类型错误。
	inline FieldValue FieldValue::MakeBool(bool v)          { FieldValue r; r.kind = FieldKind::Bool;  r.b = v; return r; }
	inline FieldValue FieldValue::MakeInt32(std::int32_t v) { FieldValue r; r.kind = FieldKind::Int32; r.i = v; return r; }
	inline FieldValue FieldValue::MakeInt64(std::int64_t v) { FieldValue r; r.kind = FieldKind::Int64; r.i = v; return r; }
	inline FieldValue FieldValue::MakeUInt32(std::uint32_t v) { FieldValue r; r.kind = FieldKind::UInt32; r.i = static_cast<std::int64_t>(v); return r; }
	inline FieldValue FieldValue::MakeUInt64(std::uint64_t v) { FieldValue r; r.kind = FieldKind::UInt64; r.i = static_cast<std::int64_t>(v); return r; }
	inline FieldValue FieldValue::MakeFloat(float v)        { FieldValue r; r.kind = FieldKind::Float;  r.d = static_cast<double>(v); return r; }
	inline FieldValue FieldValue::MakeDouble(double v)      { FieldValue r; r.kind = FieldKind::Double; r.d = v; return r; }
	inline FieldValue FieldValue::MakeString(std::string v) { FieldValue r; r.kind = FieldKind::String; r.str = std::move(v); return r; }
	inline FieldValue FieldValue::MakeVector2(Vector2 v)    { FieldValue r; r.kind = FieldKind::Vector2; r.vec2 = v; return r; }
	inline FieldValue FieldValue::MakeColor(Color v)        { FieldValue r; r.kind = FieldKind::Color; r.color = v; return r; }
	inline FieldValue FieldValue::MakeRect(Rect v)          { FieldValue r; r.kind = FieldKind::Rect;  r.rect = v; return r; }
	inline FieldValue FieldValue::MakeEnum(std::int64_t v)  { FieldValue r; r.kind = FieldKind::Enum;  r.i = v; return r; }
	inline FieldValue FieldValue::MakeComponentRef(std::uint64_t uuid) {
		FieldValue r; r.kind = FieldKind::ComponentRef; r.i = static_cast<std::int64_t>(uuid); return r;
	}
	inline FieldValue FieldValue::MakeContainer(std::vector<FieldValue> items) {
		FieldValue r; r.kind = FieldKind::Container; r.elements = std::move(items); return r;
	}

	// ═══════════════════════════════════════════════════════════
	// 编译期 kind 推导（C++ 侧唯一入口，零字符串）
	// ═══════════════════════════════════════════════════════════

	template <typename T> struct IsComponentRef : std::false_type {};
	template <typename T> struct IsComponentRef<ComponentRef<T>> : std::true_type {};

	/**
	 * @brief 从 C++ 成员类型推导 `FieldKind`
	 *
	 * 顺序有讲究：`bool` 必须在通用整型之前（`sizeof(bool)==1`，否则会被当成
	 * `Int32`）；`ComponentRef<T>` 必须在通用类型之前（它只是个包着 `uint64_t`
	 * 的类，但语义是引用而不是数字）。
	 *
	 * 落到 `Unknown` 的类型（`SDL_FRect` / `Sprite` / `GameObject*` / 容器…）
	 * 与 Phase 1.4 之前的行为**完全一致**：不序列化、检查器只读展示。
	 */
	template <typename T>
	constexpr FieldKind FieldKindOf() {
		using U = std::remove_cv_t<std::remove_reference_t<T>>;
		if constexpr (IsComponentRef<U>::value)             return FieldKind::ComponentRef;
		else if constexpr (std::is_same_v<U, bool>)         return FieldKind::Bool;
		else if constexpr (std::is_same_v<U, float>)        return FieldKind::Float;
		else if constexpr (std::is_same_v<U, double>)       return FieldKind::Double;
		else if constexpr (std::is_same_v<U, std::string>)  return FieldKind::String;
		else if constexpr (std::is_same_v<U, Vector2>)      return FieldKind::Vector2;
		else if constexpr (std::is_same_v<U, Color>)        return FieldKind::Color;
		else if constexpr (std::is_same_v<U, Rect>)         return FieldKind::Rect;
		else if constexpr (std::is_enum_v<U>)               return FieldKind::Enum;
		else if constexpr (std::is_integral_v<U>) {
			if constexpr (std::is_signed_v<U>) return sizeof(U) <= 4 ? FieldKind::Int32 : FieldKind::Int64;
			else                               return sizeof(U) <= 4 ? FieldKind::UInt32 : FieldKind::UInt64;
		}
		// ── Phase 1.6：容器与反射聚合 ──
		// 顺序在整型之后、Unknown 之前：容器是类模板，不参与整型判定。
		// `IsReflected` 要求元素/自身带 SHIT_REFLECT_BODY——不透明类类型
		//（`Sprite` / `SDL_FRect`）仍然落到 Unknown，不会被误序列化。
		else if constexpr (IsStdVector<U>::value) {
			// 元素本身必须可编解码，否则整个容器降级 Unknown。
			// **直接嵌套容器**（`vector<vector<T>>`）刻意不支持：字段只带一层
			// 元素描述符（`elementKind`/`elementTypeName`），多层嵌套需要把
			// 描述符变成递归结构才能正确编解码。半支持比不支持更危险——
			// 会静默丢数据（能读出来但写不回去）。真需要时再扩描述符。
			// 注意：`vector<SomeStruct>` 的结构体元素**可以**继续含容器字段，
			// 因为每个 `FieldInfo` 自带自己的描述符，层级由 TypeRegistry 解析。
			using E = typename StdVectorElement<U>::type;
			using EUnqual = std::remove_cv_t<std::remove_reference_t<E>>;
			if constexpr (IsStdVector<EUnqual>::value)   return FieldKind::Unknown;
			else if constexpr (FieldKindOf<E>() != FieldKind::Unknown) return FieldKind::Container;
			else if constexpr (IsReflected<EUnqual>)     return FieldKind::Container;
			else                                         return FieldKind::Unknown;
		}
		else if constexpr (IsReflected<U>)                  return FieldKind::Struct;
		else return FieldKind::Unknown;
	}

	/// @brief `FieldKind` 对应的 C++ 字节宽度（`Unknown` 返回 0）
	constexpr std::size_t FieldKindSize(FieldKind kind) {
		switch (kind) {
		case FieldKind::Bool:         return sizeof(bool);
		case FieldKind::Int32:        return sizeof(std::int32_t);
		case FieldKind::Int64:        return sizeof(std::int64_t);
		case FieldKind::UInt32:       return sizeof(std::uint32_t);
		case FieldKind::UInt64:       return sizeof(std::uint64_t);
		case FieldKind::Float:        return sizeof(float);
		case FieldKind::Double:       return sizeof(double);
		case FieldKind::String:       return sizeof(std::string);
		case FieldKind::Vector2:      return sizeof(Vector2);
		case FieldKind::Color:        return sizeof(Color);
		case FieldKind::Rect:         return sizeof(Rect);
		case FieldKind::Enum:         return sizeof(std::int32_t);
		case FieldKind::ComponentRef: return sizeof(std::uint64_t);
		// AssetRef 的载荷就是 std::string（今天存路径）。**这一行不能漏**：
		// FieldKindSize 返回 0 会让 MakeRawFieldAccessors 的宽度守卫直接拒绝
		// 建立访问器，字段静默变成"不可编解码"——资产字段会全部停止落盘。
		case FieldKind::AssetRef:     return sizeof(std::string);
		// 容器/结构体**不是**定长载荷，宽度由宿主类型决定（`std::vector<T>` 在
		// 各 STL 实现里大小不同）。返回 0 是**刻意**的：`FieldKindSize` 的语义是
		// "这个 kind 的定长载荷宽度"，而容器只能走访问器。下游的宽度守卫
		// （`MakeRawFieldAccessors`）因此会拒绝为容器生成裸内存访问器——正确，
		// 因为对 `std::vector` 做 memcpy 会双重释放。
		case FieldKind::Container:    return 0;
		case FieldKind::Struct:       return 0;
		default:                      return 0;
		}
	}

	/**
	 * @brief `kind` 是否是"字符串载荷"（`String` 与 `AssetRef`）
	 *
	 * 两者的**值与 JSON 形状完全一致**，区别只在字段级语义：`AssetRef` 表示
	 * 「这个字符串指向一个资产」。所有按 kind 分派的读写实现都应把它们走同一条
	 * 分支（`AssetRef` 只是给下游一个可识别的标签，不改编码）。
	 */
	constexpr bool IsStringLikeKind(FieldKind kind) {
		return kind == FieldKind::String || kind == FieldKind::AssetRef;
	}

	// ═══════════════════════════════════════════════════════════
	// 原生值 ↔ FieldValue（成员指针访问器的实现基础）
	// ═══════════════════════════════════════════════════════════

	// 前向声明：容器转换要递归调用它们，定义在其后。
	template <typename M> FieldValue FieldValueFromNative(const M& value);
	template <typename M> bool FieldValueToNative(const FieldValue& v, M& out);
	template <typename M> FieldValue ContainerFromNative(const M& value);
	template <typename M> bool ContainerToNative(const FieldValue& v, M& out);

	/**
	 * @brief 容器 ↔ `FieldValue::elements`（**标量元素**路径）
	 *
	 * 只处理元素类型本身可由 `FieldKindOf` 完全确定的容器（`vector<int>` /
	 * `vector<float>` / `vector<string>` / `vector<vector<int>>` …）。
	 * 元素是**反射聚合体**（`vector<AnimatorState>`）的那一路需要 `TypeInfo`
	 * 才能枚举字段，而 `TypeInfo` 定义在本头文件的下游（`TypeInfo.h` 反过来
	 * 包含本文件），因此它在 `TypeRegistry.h` 的 `installMemberAccessors` 里实现。
	 *
	 * 为什么放在这里而不是那里：`FieldKind.h` 是**不依赖反射表**的纯值层，
	 * 托管宿主/单元测试都可能只引入它。让它依赖 `TypeInfo` 会把 JSON 与整个
	 * 类型系统拖进来（正是 1.4 刻意避免的分层）。
	 */
	template <typename U>
	FieldValue ContainerFromNative(const U& value) {
		using E = typename StdVectorElement<U>::type;
		std::vector<FieldValue> items;
		items.reserve(value.size());
		for (const auto& e : value) {
			items.push_back(FieldValueFromNative<E>(e));
		}
		return FieldValue::MakeContainer(std::move(items));
	}

	template <typename M>
	FieldValue FieldValueFromNative(const M& value) {
		using U = std::remove_cv_t<M>;
		if constexpr (IsComponentRef<U>::value) {
			return FieldValue::MakeComponentRef(value.uuid());
		}
		else if constexpr (std::is_same_v<U, bool>) {
			return FieldValue::MakeBool(value);
		}
		else if constexpr (std::is_same_v<U, float>) {
			return FieldValue::MakeFloat(value);
		}
		else if constexpr (std::is_same_v<U, double>) {
			return FieldValue::MakeDouble(value);
		}
		else if constexpr (std::is_same_v<U, std::string>) {
			return FieldValue::MakeString(value);
		}
		else if constexpr (std::is_same_v<U, Vector2>) {
			return FieldValue::MakeVector2(value);
		}
		else if constexpr (std::is_same_v<U, Color>) {
			return FieldValue::MakeColor(value);
		}
		else if constexpr (std::is_same_v<U, Rect>) {
			return FieldValue::MakeRect(value);
		}
		else if constexpr (std::is_enum_v<U>) {
			return FieldValue::MakeEnum(static_cast<std::int64_t>(
				static_cast<std::underlying_type_t<U>>(value)));
		}
		else if constexpr (std::is_integral_v<U>) {
			if constexpr (std::is_signed_v<U>) {
				return sizeof(U) <= 4 ? FieldValue::MakeInt32(static_cast<std::int32_t>(value))
				                      : FieldValue::MakeInt64(static_cast<std::int64_t>(value));
			}
			else {
				return sizeof(U) <= 4 ? FieldValue::MakeUInt32(static_cast<std::uint32_t>(value))
				                      : FieldValue::MakeUInt64(static_cast<std::uint64_t>(value));
			}
		}
		else if constexpr (IsStdVector<U>::value) {
			// 标量/嵌套容器元素。反射聚合元素的那条路在 TypeRegistry.h。
			return ContainerFromNative(value);
		}
		else {
			// 不透明类型（SDL_FRect / Sprite / 指针 / 反射聚合体…）：返回 Unknown，
			// 调用方据此跳过。反射聚合体走 TypeRegistry.h 里带 TypeInfo 的实现。
			return FieldValue{};
		}
	}

	/**
	 * @brief `FieldValue` 写回原生成员
	 * @return 无法转换时返回 false，**成员保持原值**
	 *
	 * 宽容策略（与 Phase 1.4 之前 `FieldCodec` 的行为一致，不可收紧）：
	 * 数值类成员接受任何数值来源——旧存档里 `1` 是整数、`1.0` 是浮点，
	 * 若要求"kind 完全一致"，一个用旧引擎存的 `.scene` 打开就会丢一半字段。
	 * 容器/字符串类要求 kind 严格匹配（否则字节语义无从对应）。
	 */
	template <typename M>
	bool FieldValueToNative(const FieldValue& v, M& out) {
		using U = std::remove_cv_t<M>;
		if constexpr (IsComponentRef<U>::value) {
			if (!v.isNumeric()) return false;
			out.setUuid(v.asUInt64());
			return true;
		}
		else if constexpr (std::is_same_v<U, bool>) {
			if (!v.isNumeric()) return false;
			out = v.asInt64() != 0;
			return true;
		}
		else if constexpr (std::is_same_v<U, float>) {
			if (!v.isNumeric()) return false;
			out = static_cast<float>(v.asDouble());
			return true;
		}
		else if constexpr (std::is_same_v<U, double>) {
			if (!v.isNumeric()) return false;
			out = v.asDouble();
			return true;
		}
		else if constexpr (std::is_same_v<U, std::string>) {
			if (v.kind != FieldKind::String) return false;
			out = v.str;
			return true;
		}
		else if constexpr (std::is_same_v<U, Vector2>) {
			if (v.kind != FieldKind::Vector2) return false;
			out = v.vec2;
			return true;
		}
		else if constexpr (std::is_same_v<U, Color>) {
			if (v.kind != FieldKind::Color) return false;
			out = v.color;
			return true;
		}
		else if constexpr (std::is_same_v<U, Rect>) {
			if (v.kind != FieldKind::Rect) return false;
			out = v.rect;
			return true;
		}
		else if constexpr (std::is_enum_v<U>) {
			if (!v.isNumeric()) return false;
			out = static_cast<U>(static_cast<std::underlying_type_t<U>>(v.asInt64()));
			return true;
		}
		else if constexpr (std::is_integral_v<U>) {
			if (!v.isNumeric()) return false;
			out = static_cast<U>(v.asInt64());
			return true;
		}
		else if constexpr (IsStdVector<U>::value) {
			return ContainerToNative(v, out);
		}
		else {
			return false;   // 不透明类型：不支持写回
		}
	}

	/**
	 * @brief `FieldValue::elements` → 原生容器（**标量/嵌套**元素路径）
	 * @return 任一元���不可转换时返回 false，`out` 保持原值
	 *
	 * 为什么先构造临时容器再整体赋值：逐个 `push_back` 到 `out` 时若中途失败，
	 * `out` 会变成"前一半新值 + 后一半旧值"的混合体——那比直接失败更糟
	 * （调用方看到 false 会以为字段没变）。这里要么全成、要么不动。
	 */
	template <typename M>
	bool ContainerToNative(const FieldValue& v, M& out) {
		using U = std::remove_cv_t<M>;
		using E = typename StdVectorElement<U>::type;
		if (v.kind != FieldKind::Container) return false;

		U tmp;
		tmp.reserve(v.elements.size());
		for (const auto& e : v.elements) {
			E scalar{};
			if (!FieldValueToNative(e, scalar)) return false;
			tmp.push_back(std::move(scalar));
		}
		out = std::move(tmp);
		return true;
	}

	// ═══════════════════════════════════════════════════════════
	// 运行时 kind 推导（没有成员指针时的回退路径）
	// ═══════════════════════════════════════════════════════════

	/**
	 * @brief 从类型名拼写 + 实际字节数推导 `FieldKind`
	 *
	 * 只服务一种场景：**没有 `SHIT_REFLECT_BODY` 授权的类型**（插件/旧代码）。
	 * 那种情况下扫描器只能给出 libclang 的 `offset` + `size` + 类型名，取不到
	 * 成员指针，因此无法走 `FieldKindOf<T>()` 的编译期推导。本函数是那一路的
	 * 等价物——但它必须靠 `size` 兜底，因为类型名可能是错的。
	 *
	 * `size` 参与判定的两条规则（都是 Phase 1.4 之前行为的精确复刻）：
	 *   - 名字认识但宽度不符 → `Unknown`（例如拼写是 `"int"` 而实际 24 字节，
	 *     即 `AUDIT.md` S3 的退化情形）；
	 *   - 名字不认识且恰好 4 字节 → `Enum`（枚举在旧实现里就是靠"未知 4 字节"
	 *     兜住的；8 字节未知类型仍返回 `Unknown`，不冒险）。
	 */
	SHIT_API FieldKind FieldKindFromTypeName(std::string_view typeName, std::size_t size);

	/**
	 * @brief 从类型名推导**属性**的 `FieldKind`（无 `size` 可用）
	 *
	 * 与 `FieldKindFromTypeName` 的区别只有一条，但是关键的一条：**不做
	 * "未知 4 字节当枚举"的兜底**。属性值来自 getter 的线程局部槽位，宽度由
	 * 类型名唯一决定；若名字拼错（`Sprite` / `SDL_FRect` / 自定义结构体），
	 * 按 int32 去读那个槽位会读到半个对象。属性类型名不认识就一律 `Unknown`，
	 * 属性不落盘（与 Phase 1.4 之前 `propertyToJson` 返回 null 的行为一致）。
	 */
	SHIT_API FieldKind PropertyKindFromTypeName(std::string_view typeName);

	/// @brief 字段读写委托（`FieldInfo` 用；托管字段由脚本宿主提供自己的实现）
	using FieldReadFn  = std::function<FieldValue(const void*)>;
	using FieldWriteFn = std::function<bool(void*, const FieldValue&)>;

	/**
	 * @brief 为 (offset, size, kind) 生成直接内存访问器
	 *
	 * 返回的两个委托直接按 `kind` 解引用 `obj + offset`。宽度守卫在这里是
	 * **必须**的：`kind` 来自类型名猜测，`size` 才是真实字节数，两者不符说明
	 * 类型信息不可信，此时返回 `{nullptr, nullptr}` 让字段降级为不可编解码。
	 * 宁可不序列化，也不能按 4 字节去写一个 24 字节的 `std::vector`。
	 */
	SHIT_API std::pair<FieldReadFn, FieldWriteFn>
	MakeRawFieldAccessors(std::size_t offset, std::size_t size, FieldKind kind);

	/**
	 * @brief 从裸内存指针按 `kind` 取值（`PropertyInfo` 的 getter 槽位用）
	 *
	 * `PropertyInfo::getter` 的契约是「返回指向线程局部槽位的指针」，槽位类型由
	 * `kind` 决定。本函数把那个指针变成 `FieldValue`，使属性与字段共用同一套
	 * JSON 编解码——此前 `Prefab.cpp` 为属性单独维护了第二份类型白名单。
	 */
	SHIT_API FieldValue ReadRawValue(const void* p, FieldKind kind);

	/**
	 * @brief 按 `kind` 把 `FieldValue` 写进裸内存
	 * @return `kind` 不支持或 `FieldValue` 类型不兼容时返回 false，目标内存不变
	 *
	 * 为什么不是「取临时量再 memcpy」：`std::string` 是非平凡类型，memcpy 覆盖
	 * 一个已构造的 `std::string` 会泄漏它原有的缓冲区（且按标准是 UB）。
	 * 因此这里按 `kind` 分派到**真正的赋值**——与 `ReadRawValue` 严格对称。
	 */
	SHIT_API bool WriteRawValue(void* p, FieldKind kind, const FieldValue& v);

	/**
	 * @brief 把 `FieldValue` 落成对应 C++ 类型的局部量并交给 `fn` 使用
	 * @return `kind` 不支持时返回 false（`fn` 不会被调用）
	 *
	 * 用途：`PropertyInfo::setter` 的契约是「接收指向值的指针」，调用方必须
	 * 提供一个真实类型的对象。`std::string` 之类的非平凡类型无法放进固定大小的
	 * 栈缓冲，因此把临时量的构造收敛在这里，而不是散落到每个调用点。
	 */
	SHIT_API bool WithRawValue(FieldKind kind, const FieldValue& v,
	                           const std::function<void(const void*)>& fn);

} // namespace Shit
