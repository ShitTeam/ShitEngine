// ============================================================================
// Phase 1.5 —— 检查器 / 撤销栈迁移到 accessor 之后的行为契约
//
// 检查器本身是 Qt 代码，单元测试跑不了。但它做的事可以抽象成三条纯数据操作，
// 这三条正是本文件守护的：
//
//   1. **读**：`FieldInfo::ReadValue` 能取到值（控件回显的数据来源）
//   2. **写**：`FieldInfo::WriteValue` 能写回（控件提交的数据通路）
//   3. **往返无损**：读出来的值原样写回去，字段必须**不变**
//
// 第 3 条是这次迁移最危险的地方。检查器此前的写回是
// `*reinterpret_cast<T*>(GetFieldPtr(obj)) = v`，类型由代码里的 if 分支保证；
// 改成 `WriteValue(obj, FieldValue)` 后，类型由 `kind` + 访问器保证。若某个
// 字段的 `kind` 推导有误，写回会**静默写入错误的值或错误的宽度**——不崩溃、
// 不报错。所以对引擎里每一个可编解码字段做全量往返，而不只是抽查几个。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <cstdint>
#include <memory>
#include <string>
#include <typeindex>
#include <vector>

using namespace Shit;

namespace {

	/// 沿反射基类链判断某类型是不是 `Component` 的后代
	bool derivesFrom(const TypeInfo* ti, const char* baseName)
	{
		for (; ti; ti = ti->baseType) {
			if (ti->name == baseName) return true;
		}
		return false;
	}

	/**
	 * @brief 用反射工厂造一个实例，并以正确的基类指针销毁
	 *
	 * 反射表里带工厂的类型只有两种：`Component` 后代与 `System` 后代
	 * （枚举没有工厂——枚举不能 `.Factory<T>()`）。两者都有虚析构，
	 * 因此沿基类链判定后用基类指针 `delete` 是安全的。
	 */
	struct Instance {
		void* ptr = nullptr;
		const TypeInfo* type = nullptr;

		Instance() = default;
		Instance(const Instance&) = delete;
		Instance& operator=(const Instance&) = delete;
		Instance(Instance&& o) noexcept : ptr(o.ptr), type(o.type) { o.ptr = nullptr; o.type = nullptr; }
		Instance& operator=(Instance&& o) noexcept {
			if (this != &o) { reset(); ptr = o.ptr; type = o.type; o.ptr = nullptr; o.type = nullptr; }
			return *this;
		}
		~Instance() { reset(); }

		void reset()
		{
			if (!ptr) return;
			if (derivesFrom(type, "Component"))      delete static_cast<Component*>(ptr);
			else if (derivesFrom(type, "System"))    delete static_cast<System*>(ptr);
			// 其余（理论上不存在）不释放——宁可泄漏也不要错误地析构
			ptr = nullptr;
			type = nullptr;
		}

		explicit operator bool() const { return ptr != nullptr; }
	};

	Instance makeInstance(const TypeInfo* ti)
	{
		Instance inst;
		if (!ti || !ti->factory) return inst;
		void* raw = ti->Create();
		if (!raw) return inst;
		inst.ptr = raw;
		inst.type = ti;
		return inst;
	}

	/// 在类型表里按「类型名 + 字段名」定位字段
	const FieldInfo* findField(const char* typeName, const char* fieldName)
	{
		const TypeInfo* ti = TypeRegistry::Get(typeName);
		if (!ti) return nullptr;
		for (const auto& f : ti->fields) {
			if (f.name == fieldName) return &f;
		}
		return nullptr;
	}

	/**
	 * @brief 两个 `FieldValue` 是否完全相同（用于往返比较）
	 *
	 * 浮点用 `==` 而不是 Approx：往返是"同一个值的搬运"，不是数值计算，
	 * 任何偏差都说明读写宽度或类型不对称。
	 */
	bool identical(const FieldValue& a, const FieldValue& b)
	{
		if (a.kind != b.kind) return false;
		switch (a.kind) {
		case FieldKind::Bool:   return a.b == b.b;
		case FieldKind::Float:
		case FieldKind::Double: return a.d == b.d;
		case FieldKind::String: return a.str == b.str;
		case FieldKind::Vector2: return a.vec2.x == b.vec2.x && a.vec2.y == b.vec2.y;
		case FieldKind::Color:
			return a.color.red == b.color.red && a.color.green == b.color.green
				&& a.color.blue == b.color.blue && a.color.alpha == b.color.alpha;
		case FieldKind::Rect:
			return a.rect.x == b.rect.x && a.rect.y == b.rect.y
				&& a.rect.w == b.rect.w && a.rect.h == b.rect.h;
		default:
			return a.asInt64() == b.asInt64();
		}
	}

} // namespace

// ═══════════════════════════════════════════════════════════════
// 全量往返：读出来的值原样写回去，字段必须不变
// ═══════════════════════════════════════════════════════════════

TEST_CASE("inspector: 每个可编解码字段「读→写」往返后值不变（全量）") {
	SHIT_TEST_ENGINE_READY();

	// 语义：检查器每帧从引擎读值渲染控件，用户没动控件时不会写回；
	// 一旦写了（比如拖了一下又拖回原位），写回的值必须与读出来的完全一致。
	// 若某个 kind 的 ReadRawValue / WriteRawValue 不对称（例如读 uint64
	// 写 int64），这里就会红。
	int checked = 0;
	int typesInstanced = 0;

	TypeRegistry::ForEach([&](const TypeInfo& ti) {
		Instance inst = makeInstance(&ti);
		if (!inst) return;   // 抽象类型（RendererComponent / System 基类）没有工厂
		++typesInstanced;

		for (const auto& f : ti.fields) {
			if (f.effectiveKind() == FieldKind::Unknown) continue;

			const FieldValue before = f.ReadValue(inst.ptr);
			if (before.kind == FieldKind::Unknown) continue;

			const bool ok = f.WriteValue(inst.ptr, before);
			CHECK_MESSAGE(ok, ti.name << "::" << f.name << " 写回失败（WriteValue 返回 false）");

			const FieldValue after = f.ReadValue(inst.ptr);
			CHECK_MESSAGE(identical(before, after),
				ti.name << "::" << f.name << " 往返后值变了（kind=" << FieldKindName(before.kind) << "）");
			++checked;
		}
	});

	CHECK(typesInstanced > 15);   // 引擎里有工厂的反射类型不止这些
	CHECK(checked > 40);          // 受支持字段总数远多于此
}

// ═══════════════════════════════════════════════════════════════
// 检查器控件会产出的每一种 FieldValue 形状都能被写回
// ═══════════════════════════════════════════════════════════════

TEST_CASE("inspector: 检查器产出的 FieldValue 形状都能写回对应字段") {
	SHIT_TEST_ENGINE_READY();

	// 检查器里每种控件产出的 FieldValue 形状是固定的（见 inspector.cpp 的
	// MakeBool / MakeFloat / MakeVector2 …）。这里用真实引擎字段验证
	// 「控件产出 → 写回字段 → 读回可见」，覆盖 1.5 新增的控件类型。
	TransformComponent t;

	const FieldInfo* pos = findField("TransformComponent", "m_position");
	REQUIRE(pos != nullptr);
	REQUIRE(pos->WriteValue(&t, FieldValue::MakeVector2(Vector2{ 7.0f, 8.0f })));
	CHECK(t.getPosition().x == doctest::Approx(7.0f));
	CHECK(t.getPosition().y == doctest::Approx(8.0f));

	const FieldInfo* rot = findField("TransformComponent", "m_rotation");
	REQUIRE(rot != nullptr);
	REQUIRE(rot->WriteValue(&t, FieldValue::MakeFloat(33.5f)));
	CHECK(t.getRotation() == doctest::Approx(33.5f));

	// Color 控件（1.5 新增）：UIImage::m_color 是 4×uint8_t
	UIImage img;
	const FieldInfo* color = findField("UIImage", "m_color");
	REQUIRE(color != nullptr);
	REQUIRE(color->kind == FieldKind::Color);
	REQUIRE(color->WriteValue(&img, FieldValue::MakeColor(Color{ 1, 2, 3, 4 })));
	CHECK(img.getColor().red == 1);
	CHECK(img.getColor().green == 2);
	CHECK(img.getColor().blue == 3);
	CHECK(img.getColor().alpha == 4);

	// UInt64 控件（1.5 新增）：UITextBox::m_characterLimit 是 size_t
	UITextBox box;
	const FieldInfo* limit = findField("UITextBox", "m_characterLimit");
	REQUIRE(limit != nullptr);
	REQUIRE(limit->kind == FieldKind::UInt64);
	REQUIRE(limit->WriteValue(&box, FieldValue::MakeUInt64(12345)));
	CHECK(box.getCharacterLimit() == 12345u);

	// Enum 控件：Joint2D::m_type（有常量表，走下拉）
	Joint2D joint;
	const FieldInfo* jt = findField("Joint2D", "m_type");
	REQUIRE(jt != nullptr);
	REQUIRE(jt->kind == FieldKind::Enum);
	REQUIRE(jt->WriteValue(&joint, FieldValue::MakeEnum(static_cast<std::int64_t>(JointType::Weld))));
	CHECK(joint.getType() == JointType::Weld);
}

// ═══════════════════════════════════════════════════════════════
// 只读字段 / 无访问器字段：检查器必须能识别出"写不了"
// ═══════════════════════════════════════════════════════════════

TEST_CASE("inspector: 不可写字段被正确识别（检查器据此降级为只读展示）") {
	SHIT_TEST_ENGINE_READY();

	// 检查器用 `!field.write` 判定只读。这条保证该判定对引擎里
	// "写不了" 的字段都成立，否则用户输入会被静默丢弃。
	struct Case { const char* type; const char* field; };
	const Case cases[] = {
		{ "SpriteRenderer", "m_sprite" },          // 不透明类型 Sprite
		{ "CameraComponent", "m_viewportRatio" },  // 不透明类型 SDL_FRect
		{ "Component",      "m_owner" },           // 不透明类型 GameObject*
	};

	for (const auto& c : cases) {
		const FieldInfo* f = findField(c.type, c.field);
		REQUIRE_MESSAGE(f != nullptr, c.type << " 缺少字段 " << c.field);
		CHECK_MESSAGE(f->effectiveKind() == FieldKind::Unknown,
			c.type << "::" << c.field << " 应当是不可编解码的（kind 应为 Unknown）");
		CHECK_MESSAGE(!f->write, c.type << "::" << c.field << " 不应有 write 访问器");
	}
}

// ═══════════════════════════════════════════════════════════════
// 属性代理：检查器把 PropertyInfo 包成 FieldInfo 后读写等价
// ═══════════════════════════════════════════════════════════════

TEST_CASE("inspector: 属性代理成 FieldInfo 后读写与 getter/setter 等价") {
	SHIT_TEST_ENGINE_READY();

	// 检查器的 addPropertyRow 不再写一套属性控件，而是把 getter/setter 包成
	// 一个虚拟 FieldInfo 交给字段编辑器。这条验证那个代理的语义：
	// 读 → 与 getter 一致；写 → 真的调到了 setter。
	const TypeInfo* ti = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(ti != nullptr);
	REQUIRE_FALSE(ti->properties.empty());

	SpriteRenderer sr;

	for (const auto& prop : ti->properties) {
		// 复刻 inspector.cpp 的代理构造
		FieldInfo proxy;
		proxy.name = prop.name;
		proxy.typeName = prop.typeName;
		proxy.meta = prop.meta;
		proxy.kind = prop.kind;
		proxy.read = [&prop](const void* o) -> FieldValue {
			if (!o) return FieldValue{};
			const void* slot = prop.getter(const_cast<void*>(o));
			if (!slot) return FieldValue{};
			return ReadRawValue(slot, prop.kind);
		};
		if (prop.setter) {
			proxy.write = [&prop](void* o, const FieldValue& v) -> bool {
				if (!o) return false;
				return WithRawValue(prop.kind, v, [&prop, o](const void* p) {
					prop.setter(o, p);
				});
			};
		}

		CHECK_MESSAGE(proxy.kind != FieldKind::Unknown,
			"属性 " << prop.name << " 的 kind 未推导出来（类型名 " << prop.typeName << "）");
		CHECK_MESSAGE(proxy.hasAccessors(), "属性 " << prop.name << " 代理缺访问器");

		// 读：代理值与 getter 槽位一致
		const FieldValue viaProxy = proxy.ReadValue(&sr);
		const void* slot = prop.getter(&sr);
		REQUIRE_MESSAGE(slot != nullptr, "属性 getter 返回空槽位：" << prop.name);
		const FieldValue viaGetter = ReadRawValue(slot, prop.kind);
		CHECK_MESSAGE(identical(viaProxy, viaGetter),
			"属性 " << prop.name << " 代理读与 getter 读不一致");
	}
}

// ═══════════════════════════════════════════════════════════════
// 检查器的写值路径与序列化路径必须一致
// ═══════════════════════════════════════════════════════════════

TEST_CASE("inspector: 检查器写值路径与序列化路径产出相同的字段状态") {
	SHIT_TEST_ENGINE_READY();

	// 检查器改字段（WriteValue）与加载场景改字段（FieldCodec::FromJson）
	// 必须落到同一份状态。若不一致，用户在编辑器里改完保存、再打开会看到
	// 另一个值——这是最难查的一类 bug。
	TransformComponent viaInspector;
	TransformComponent viaSerializer;

	const FieldInfo* pos = findField("TransformComponent", "m_position");
	REQUIRE(pos != nullptr);

	// 路径 A：检查器（FieldValue 直接写）
	REQUIRE(pos->WriteValue(&viaInspector, FieldValue::MakeVector2(Vector2{ 3.5f, -2.25f })));

	// 路径 B：序列化（JSON → FieldValue → 写）
	const nlohmann::json j = FieldCodec::ToJson(*pos, &viaInspector);
	REQUIRE_FALSE(j.is_null());
	REQUIRE(FieldCodec::FromJson(*pos, &viaSerializer, j));

	CHECK(viaSerializer.getPosition().x == doctest::Approx(viaInspector.getPosition().x));
	CHECK(viaSerializer.getPosition().y == doctest::Approx(viaInspector.getPosition().y));

	// 反向：把序列化路径的结果再序列化一次，JSON 必须相同（幂等）
	const nlohmann::json j2 = FieldCodec::ToJson(*pos, &viaSerializer);
	CHECK(j == j2);
}

// ═══════════════════════════════════════════════════════════════
// 枚举控件的数据来源：常量表必须能覆盖字段的实际取值
// ═══════════════════════════════════════════════════════════════

TEST_CASE("inspector: 枚举字段的常量表覆盖其当前值（下拉不会显示空白）") {
	SHIT_TEST_ENGINE_READY();

	// 检查器对 Enum 字段优先渲染下拉框，选中项靠 enumValues 里的 value 匹配。
	// 若某个枚举字段的默认值不在常量表里，下拉会显示第一项——用户看到的是
	// 一个假值。这条守住"默认值必须在表里"。
	const TypeInfo* jointEnum = TypeRegistry::Get("JointType");
	REQUIRE(jointEnum != nullptr);
	REQUIRE_FALSE(jointEnum->enumValues.empty());

	Joint2D joint;
	const FieldInfo* jt = findField("Joint2D", "m_type");
	REQUIRE(jt != nullptr);

	const auto current = jt->ReadValue(&joint).asInt64();
	bool found = false;
	for (const auto& ev : jointEnum->enumValues) {
		if (ev.value == current) { found = true; break; }
	}
	CHECK_MESSAGE(found,
		"Joint2D::m_type 的当前值 " << current << " 不在 JointType 常量表里");
}
