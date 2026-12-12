// ============================================================================
// FieldKind + FieldValue —— Phase 1.4 的跨语言字段契约
//
// 这些用例守护的东西与 test_field_codec.cpp 不同：
//   - test_field_codec 测「某个已知字段能不能往返」；
//   - 这里测「kind 推导本身对不对」，以及「访问器与直读内存是否等价」。
//
// 后者是本次重构最容易悄悄错的地方：访问器绕开了 `offset`，一旦成员指针与
// 扫描器报告的 offset 分叉，序列化会读写到**别的字段**——不崩溃、不报错，
// 只是数据静默错位。所以这里逐字段对拍。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <cstring>
#include <typeindex>
#include <vector>

using namespace Shit;

namespace {

	/// 在类型的反射字段表里按名查找
	const FieldInfo* findField(const TypeInfo* ti, const char* name) {
		if (!ti) return nullptr;
		for (const auto& f : ti->fields) {
			if (f.name == name) return &f;
		}
		return nullptr;
	}

	/// 测试宿主：覆盖引擎里不存在的字段形态（各种整型宽度、枚举、引用）
	struct KindFixture {
		bool            flag = true;
		int             i32 = -7;
		long long       i64 = -1234567890123LL;
		unsigned int    u32 = 4000000000u;
		unsigned long long u64 = 18000000000000000000ull;
		float           f = 1.5f;
		double          d = 2.25;
		std::string     s = "hello";
		Vector2         v{ 3.0f, 4.0f };
		Color           c{ 10, 20, 30, 40 };
		Rect            r{ 1.0f, 2.0f, 3.0f, 4.0f };
		JointType       e = JointType::Weld;
		ComponentRef<RigidBody2D> ref;
	};

	enum class KindFixtureEnum : int { A = 0, B = 1, C = 2 };

	/// 反射聚合体 fixture（Phase 1.6 容器元素用）。
	///
	/// 必须带 `SHIT_REFLECT_BODY`——`FieldKindOf<vector<T>>()` 靠 ADL 探针
	/// 判断"元素是反射聚合体"还是"不透明类类型"。没有这行，`vector<KindFixtureStruct>`
	/// 会落到 Unknown（正是 1.6 之前的行为）。它不需要 `.gen.h` 注册也能参与
	/// **kind 推导**；要真正读写容器元素，则需注册进 TypeRegistry。
	struct SHIT_REFLECT(BlackList) KindFixtureStruct {
		SHIT_REFLECT_BODY(KindFixtureStruct)
	public:
		int         id = 1;
		float       weight = 0.5f;
		std::string label = "x";
	};

} // namespace

// ═══════════════════════════════════════════════════════════════
// 编译期 kind 推导
// ═══════════════════════════════════════════════════════════════

TEST_CASE("fieldkind: 编译期推导覆盖全部受支持类型") {
	// 这一组是纯编译期断言（static_assert 在函数体内也合法，但用 CHECK 便于
	// 失败时看到具体是哪一行；两者都保留——static_assert 是编译门禁，CHECK 是报告）
	static_assert(FieldKindOf<bool>()          == FieldKind::Bool);
	static_assert(FieldKindOf<int>()           == FieldKind::Int32);
	static_assert(FieldKindOf<long long>()     == FieldKind::Int64);
	static_assert(FieldKindOf<unsigned int>()  == FieldKind::UInt32);
	static_assert(FieldKindOf<std::size_t>()   == FieldKind::UInt64);
	static_assert(FieldKindOf<float>()         == FieldKind::Float);
	static_assert(FieldKindOf<double>()        == FieldKind::Double);
	static_assert(FieldKindOf<std::string>()   == FieldKind::String);
	static_assert(FieldKindOf<Vector2>()       == FieldKind::Vector2);
	static_assert(FieldKindOf<Color>()         == FieldKind::Color);
	static_assert(FieldKindOf<Rect>()          == FieldKind::Rect);
	static_assert(FieldKindOf<JointType>()     == FieldKind::Enum);
	static_assert(FieldKindOf<KindFixtureEnum>() == FieldKind::Enum);
	static_assert(FieldKindOf<ComponentRef<RigidBody2D>>() == FieldKind::ComponentRef);

	// 不透明类型必须落到 Unknown（否则会被当成数字按错误宽度读写）
	static_assert(FieldKindOf<SDL_FRect>()     == FieldKind::Unknown);
	static_assert(FieldKindOf<Sprite>()        == FieldKind::Unknown);
	static_assert(FieldKindOf<GameObject*>()   == FieldKind::Unknown);

	// Phase 1.6：容器与反射聚合体
	static_assert(FieldKindOf<std::vector<int>>()       == FieldKind::Container);
	static_assert(FieldKindOf<std::vector<float>>()     == FieldKind::Container);
	static_assert(FieldKindOf<std::vector<std::string>>() == FieldKind::Container);
	// 反射聚合体元素（带 SHIT_REFLECT_BODY）也是 Container
	static_assert(FieldKindOf<std::vector<KindFixtureStruct>>() == FieldKind::Container);
	// 元素不可编解码 → 整个容器 Unknown（不能按错误宽度读写）
	static_assert(FieldKindOf<std::vector<SDL_FRect>>() == FieldKind::Unknown);
	// 直接嵌套容器刻意不支持（见 FieldKindOf 注释）
	static_assert(FieldKindOf<std::vector<std::vector<int>>>() == FieldKind::Unknown);
	// 反射聚合体自身（非容器）是 Struct
	static_assert(FieldKindOf<KindFixtureStruct>()      == FieldKind::Struct);

	// bool 必须在整型之前判定：sizeof(bool)==1，若走整型分支会变成 Int32
	CHECK(FieldKindOf<bool>() == FieldKind::Bool);
}

TEST_CASE("fieldkind: const / 引用限定不影响推导") {
	// 成员指针重载会把 M 推导成带 cv 的类型（如 `const float`），
	// 若不剥 cv 会全部落到 Unknown——这是"字段静默不序列化"的经典成因
	static_assert(FieldKindOf<const float>()        == FieldKind::Float);
	static_assert(FieldKindOf<const std::string>()  == FieldKind::String);
	static_assert(FieldKindOf<volatile int>()       == FieldKind::Int32);
	CHECK(FieldKindOf<const float>() == FieldKind::Float);
}

TEST_CASE("fieldkind: FieldKindSize 与实际 sizeof 一致") {
	CHECK(FieldKindSize(FieldKind::Bool)         == sizeof(bool));
	CHECK(FieldKindSize(FieldKind::Int32)        == sizeof(int32_t));
	CHECK(FieldKindSize(FieldKind::Int64)        == sizeof(int64_t));
	CHECK(FieldKindSize(FieldKind::UInt32)       == sizeof(uint32_t));
	CHECK(FieldKindSize(FieldKind::UInt64)       == sizeof(uint64_t));
	CHECK(FieldKindSize(FieldKind::Float)        == sizeof(float));
	CHECK(FieldKindSize(FieldKind::Double)       == sizeof(double));
	CHECK(FieldKindSize(FieldKind::String)       == sizeof(std::string));
	CHECK(FieldKindSize(FieldKind::Vector2)      == sizeof(Vector2));
	CHECK(FieldKindSize(FieldKind::Color)        == sizeof(Color));
	CHECK(FieldKindSize(FieldKind::Rect)         == sizeof(Rect));
	CHECK(FieldKindSize(FieldKind::Enum)         == sizeof(int32_t));
	CHECK(FieldKindSize(FieldKind::ComponentRef) == sizeof(uint64_t));
	CHECK(FieldKindSize(FieldKind::Unknown)      == 0);
}

// ═══════════════════════════════════════════════════════════════
// 运行时推导（无成员指针的回退路径）
// ═══════════════════════════════════════════════════════════════

TEST_CASE("fieldkind: 运行时按类型名推导（无成员指针路径）") {
	CHECK(FieldKindFromTypeName("float", 4)        == FieldKind::Float);
	CHECK(FieldKindFromTypeName("Shit::Vector2", 8) == FieldKind::Vector2);
	CHECK(FieldKindFromTypeName("std::string", sizeof(std::string)) == FieldKind::String);
	CHECK(FieldKindFromTypeName("Color", 4)        == FieldKind::Color);
	CHECK(FieldKindFromTypeName("Rect", 16)        == FieldKind::Rect);
	CHECK(FieldKindFromTypeName("bool", 1)         == FieldKind::Bool);
	CHECK(FieldKindFromTypeName("int", 4)          == FieldKind::Int32);
	CHECK(FieldKindFromTypeName("long long", 8)    == FieldKind::Int64);
	CHECK(FieldKindFromTypeName("size_t", 8)       == FieldKind::UInt64);
	CHECK(FieldKindFromTypeName("ComponentRef<RigidBody2D>", 8) == FieldKind::ComponentRef);
}

TEST_CASE("fieldkind: 类型名与宽度不符时一律 Unknown（审计 S3 的正面对抗）") {
	// libclang 解析 std::vector 失败时会把拼写退化成 "int" 且报 size=4，
	// 真 vector 是 24 字节。名字认识但宽度不符 → 必须拒绝，不能按 4 字节写。
	CHECK(FieldKindFromTypeName("int", 24)     == FieldKind::Unknown);
	CHECK(FieldKindFromTypeName("float", 8)    == FieldKind::Unknown);
	CHECK(FieldKindFromTypeName("Vector2", 4)  == FieldKind::Unknown);
	CHECK(FieldKindFromTypeName("bool", 4)     == FieldKind::Unknown);
	CHECK(FieldKindFromTypeName("std::string", 4) == FieldKind::Unknown);
}

TEST_CASE("fieldkind: 未知类型仅 4 字节时兜底为枚举（与旧行为一致）") {
	// 旧实现末尾就是"未知 4 字节按 int32 往返"；枚举靠这条兜住
	CHECK(FieldKindFromTypeName("SomeEnum", 4)    == FieldKind::Enum);
	CHECK(FieldKindFromTypeName("MyGame::State", 4) == FieldKind::Enum);

	// 8 字节未知类型不能猜——可能是 std::vector 以外的任何东西
	CHECK(FieldKindFromTypeName("SomeStruct", 8)  == FieldKind::Unknown);
	CHECK(FieldKindFromTypeName("SomeStruct", 24) == FieldKind::Unknown);
}

TEST_CASE("fieldkind: 属性推导不做 4 字节兜底") {
	// 属性值在 getter 的线程局部槽位里，没有 size 可交叉验证。
	// 名字不认识就必须 Unknown，否则按 int32 读会读到半个对象。
	CHECK(PropertyKindFromTypeName("float")       == FieldKind::Float);
	CHECK(PropertyKindFromTypeName("std::string") == FieldKind::String);
	CHECK(PropertyKindFromTypeName("Shit::Vector2") == FieldKind::Vector2);

	CHECK(PropertyKindFromTypeName("Sprite")      == FieldKind::Unknown);
	CHECK(PropertyKindFromTypeName("SDL_FRect")   == FieldKind::Unknown);
	CHECK(PropertyKindFromTypeName("SomeEnum")    == FieldKind::Unknown);
}

// ═══════════════════════════════════════════════════════════════
// 裸内存访问器（无成员指针路径的运行时实现）
// ═══════════════════════════════════════════════════════════════

TEST_CASE("fieldkind: 裸内存访问器按 kind 正确往返") {
	KindFixture fx;

	auto roundTrip = [&fx](const char* label, std::size_t offset, FieldKind kind) {
		auto [r, w] = MakeRawFieldAccessors(offset, FieldKindSize(kind), kind);
		REQUIRE_MESSAGE(static_cast<bool>(r), label << " 未获得读访问器");
		REQUIRE_MESSAGE(static_cast<bool>(w), label << " 未获得写访问器");
		const FieldValue before = r(&fx);
		CHECK_MESSAGE(before.kind == kind, label << " 读出的 kind 不符");
		CHECK_MESSAGE(w(&fx, before), label << " 写回失败");
		const FieldValue after = r(&fx);
		CHECK_MESSAGE(after.kind == kind, label << " 写回后 kind 不符");
	};

	roundTrip("flag", offsetof(KindFixture, flag), FieldKind::Bool);
	roundTrip("i32",  offsetof(KindFixture, i32),  FieldKind::Int32);
	roundTrip("i64",  offsetof(KindFixture, i64),  FieldKind::Int64);
	roundTrip("u32",  offsetof(KindFixture, u32),  FieldKind::UInt32);
	roundTrip("u64",  offsetof(KindFixture, u64),  FieldKind::UInt64);
	roundTrip("f",    offsetof(KindFixture, f),    FieldKind::Float);
	roundTrip("d",    offsetof(KindFixture, d),    FieldKind::Double);
	roundTrip("s",    offsetof(KindFixture, s),    FieldKind::String);
	roundTrip("v",    offsetof(KindFixture, v),    FieldKind::Vector2);
	roundTrip("c",    offsetof(KindFixture, c),    FieldKind::Color);
	roundTrip("r",    offsetof(KindFixture, r),    FieldKind::Rect);
	roundTrip("e",    offsetof(KindFixture, e),    FieldKind::Enum);
	roundTrip("ref",  offsetof(KindFixture, ref),  FieldKind::ComponentRef);
}

TEST_CASE("fieldkind: 裸内存访问器保留具体值") {
	KindFixture fx;

	auto get = [&fx](std::size_t offset, FieldKind kind) {
		auto [r, w] = MakeRawFieldAccessors(offset, FieldKindSize(kind), kind);
		REQUIRE(r);
		return r(&fx);
	};

	CHECK(get(offsetof(KindFixture, flag), FieldKind::Bool).b == true);
	CHECK(get(offsetof(KindFixture, i32), FieldKind::Int32).asInt64() == -7);
	CHECK(get(offsetof(KindFixture, i64), FieldKind::Int64).asInt64() == -1234567890123LL);
	CHECK(get(offsetof(KindFixture, u32), FieldKind::UInt32).asUInt64() == 4000000000u);
	CHECK(get(offsetof(KindFixture, u64), FieldKind::UInt64).asUInt64() == 18000000000000000000ull);
	CHECK(get(offsetof(KindFixture, f), FieldKind::Float).asDouble() == doctest::Approx(1.5));
	CHECK(get(offsetof(KindFixture, d), FieldKind::Double).asDouble() == doctest::Approx(2.25));
	CHECK(get(offsetof(KindFixture, s), FieldKind::String).str == "hello");
	CHECK(get(offsetof(KindFixture, v), FieldKind::Vector2).vec2.x == doctest::Approx(3.0f));
	CHECK(get(offsetof(KindFixture, c), FieldKind::Color).color.alpha == 40);
	CHECK(get(offsetof(KindFixture, r), FieldKind::Rect).rect.w == doctest::Approx(3.0f));
	CHECK(get(offsetof(KindFixture, e), FieldKind::Enum).asInt64() == static_cast<int64_t>(JointType::Weld));
}

TEST_CASE("fieldkind: 宽度不符时不提供访问器") {
	// kind 说是 4 字节，size 说 24：类型信息不可信，必须降级为不可编解码
	auto [r, w] = MakeRawFieldAccessors(0, 24, FieldKind::Int32);
	CHECK_FALSE(r);
	CHECK_FALSE(w);

	auto [r2, w2] = MakeRawFieldAccessors(0, 4, FieldKind::Unknown);
	CHECK_FALSE(r2);
	CHECK_FALSE(w2);
}

TEST_CASE("fieldkind: WriteRawValue 对 std::string 做真赋值而非 memcpy") {
	// memcpy 覆盖一个已构造的 std::string 会泄漏它原有的堆缓冲区（且是 UB）。
	// 这里无法直接断言"缓冲区地址变了"——短字符串走 SSO 不重新分配，
	// 长字符串赋短值也可能复用缓冲。能可靠断言的是：内容正确、且旧内容不残留。
	std::string target = "a very long string that definitely allocates on the heap 0123456789";
	const std::size_t oldCapacity = target.capacity();

	FieldValue v = FieldValue::MakeString("short");
	REQUIRE(WriteRawValue(&target, FieldKind::String, v));
	CHECK(target == "short");
	// 赋值不会把容量撑大（若实现是 memcpy，容量字段会被垃圾覆盖，通常表现为
	// 容量变成荒谬值或直接崩溃；这里只能做弱断言）
	CHECK(target.capacity() >= target.size());
	CHECK(target.capacity() <= oldCapacity);

	// 类型不符必须拒绝且不改内容
	FieldValue wrong = FieldValue::MakeFloat(1.0f);
	CHECK_FALSE(WriteRawValue(&target, FieldKind::String, wrong));
	CHECK(target == "short");
}

TEST_CASE("fieldkind: 手工构造的 FieldInfo 仍按类型名回退推导（兼容路径）") {
	// FieldInfo 是公开结构体，插件/测试/编辑器都可能手工构造（只填 typeName+offset+size）。
	// 那类字段的 kind 是默认的 Unknown，若下游只看 kind 会突然全部不可序列化——
	// 这是重构不能引入的倒退。effectiveKind() 必须按旧逻辑回退。
	alignas(8) unsigned char buffer[64] = {};
	int32_t enumValue = 5;
	std::memcpy(buffer, &enumValue, sizeof(enumValue));

	FieldInfo fake;
	fake.name = "m_state";
	fake.offset = 0;
	fake.size = 4;
	fake.typeName = "SomeEnum";        // 未注册的枚举名
	CHECK(fake.kind == FieldKind::Unknown);          // 显式未设置
	CHECK(fake.effectiveKind() == FieldKind::Enum);  // 回退推导：4 字节未知 → 枚举

	auto j = FieldCodec::ToJson(fake, buffer);
	REQUIRE(j.is_number_integer());
	CHECK(j.get<int32_t>() == 5);

	// 宽度不符的退化类型仍被拒绝（S3 防线不因回退而失效）
	FieldInfo degenerate;
	degenerate.name = "m_container";
	degenerate.offset = 0;
	degenerate.size = 24;
	degenerate.typeName = "int";
	CHECK(degenerate.effectiveKind() == FieldKind::Unknown);
	CHECK(FieldCodec::ToJson(degenerate, buffer).is_null());
	CHECK_FALSE(FieldCodec::FromJson(degenerate, buffer, nlohmann::json(7)));
}

TEST_CASE("fieldkind: 属性也带 kind，且与字段共用 FieldValue 通道") {
	SHIT_TEST_ENGINE_READY();

	// Phase 1.4 顺带删掉了 Prefab.cpp 为属性单独维护的第二份类型白名单
	// （propertyToJson / propertyFromJson）。属性走 FieldValue 通道的前提是
	// PropertyInfo 也有 kind——这里验证它确实被推导出来了。
	const TypeInfo* ti = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(ti != nullptr);
	REQUIRE(ti->properties.size() >= 5);   // flipped + sourceRect X/Y/W/H

	for (const auto& prop : ti->properties) {
		CHECK_MESSAGE(prop.kind != FieldKind::Unknown,
			"SpriteRenderer 属性 " << prop.name << " 的 kind 未推导出来"
			                       << "（typeName=" << prop.typeName << "）");
	}

	// 逐个确认具体 kind
	auto propKind = [ti](const char* name) {
		for (const auto& p : ti->properties) {
			if (p.name == name) return p.kind;
		}
		return FieldKind::Unknown;
	};
	CHECK(propKind("flipped")       == FieldKind::Bool);
	CHECK(propKind("sourceRectX")   == FieldKind::Float);
	CHECK(propKind("sourceRectY")   == FieldKind::Float);
	CHECK(propKind("sourceRectW")   == FieldKind::Float);
	CHECK(propKind("sourceRectH")   == FieldKind::Float);
}

TEST_CASE("fieldkind: 属性经 FieldCodec 往返（原 Prefab 第二份白名单的职责）") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(ti != nullptr);

	const PropertyInfo* flipped = nullptr;
	const PropertyInfo* rectX = nullptr;
	for (const auto& p : ti->properties) {
		if (p.name == "flipped") flipped = &p;
		if (p.name == "sourceRectX") rectX = &p;
	}
	REQUIRE(flipped != nullptr);
	REQUIRE(rectX != nullptr);

	SpriteRenderer sr;
	sr.setFlipped(true);
	sr.setSourceRectX(12.5f);

	// bool 属性
	auto jf = FieldCodec::ToJson(*flipped, &sr);
	REQUIRE(jf.is_boolean());
	CHECK(jf.get<bool>() == true);

	sr.setFlipped(false);
	CHECK(FieldCodec::FromJson(*flipped, &sr, jf));
	CHECK(sr.isFlipped() == true);

	// float 属性
	auto jx = FieldCodec::ToJson(*rectX, &sr);
	REQUIRE(jx.is_number());
	CHECK(jx.get<float>() == doctest::Approx(12.5f));

	sr.setSourceRectX(0.0f);
	CHECK(FieldCodec::FromJson(*rectX, &sr, jx));
	CHECK(sr.getSourceRectX() == doctest::Approx(12.5f));

	// 类型不匹配必须拒绝且不改值
	CHECK_FALSE(FieldCodec::FromJson(*rectX, &sr, nlohmann::json("nope")));
	CHECK(sr.getSourceRectX() == doctest::Approx(12.5f));
}

TEST_CASE("fieldkind: 只读属性（无 setter）不落盘") {
	// 无 setter 的属性值无法在加载时恢复，写进存档只会造成"看起来存了但读不回来"
	PropertyInfo readOnlyProp;
	readOnlyProp.name = "derived";
	readOnlyProp.kind = FieldKind::Float;
	readOnlyProp.getter = [](void*) -> void* { return nullptr; };
	readOnlyProp.setter = nullptr;

	float dummy = 1.0f;
	CHECK(FieldCodec::ToJson(readOnlyProp, &dummy).is_null());
	CHECK_FALSE(FieldCodec::FromJson(readOnlyProp, &dummy, nlohmann::json(2.0)));
}

// ═══════════════════════════════════════════════════════════════
// 引擎真实类型：访问器必须与扫描器报告的 offset 等价
// ═══════════════════════════════════════════════════════════════

TEST_CASE("fieldkind: 引擎组件字段的 kind 已全部推导出来") {
	SHIT_TEST_ENGINE_READY();

	// 每个已知受支持的字段都必须有非 Unknown 的 kind + 一对访问器。
	// 若某字段意外落到 Unknown，它在编辑器里会变成只读、保存时静默丢失。
	struct Expect { const char* type; const char* field; FieldKind kind; };
	const Expect expects[] = {
		{ "TransformComponent", "m_position", FieldKind::Vector2 },
		{ "TransformComponent", "m_scale",    FieldKind::Vector2 },
		{ "TransformComponent", "m_rotation", FieldKind::Float },
		{ "SpriteRenderer",     "m_texturePath", FieldKind::AssetRef },
		{ "CameraComponent",    "m_worldSize",   FieldKind::Vector2 },
		{ "CameraComponent",    "m_zoom",        FieldKind::Float },
		{ "CameraComponent",    "m_priority",    FieldKind::Int32 },
		{ "CameraComponent",    "m_isEnabled",   FieldKind::Bool },
		{ "Tilemap",            "m_tileWidth",   FieldKind::Int32 },
		{ "Tilemap",            "m_tiles",       FieldKind::Container },
		{ "Tilemap",            "m_texturePath", FieldKind::AssetRef },
		{ "UIText",             "m_fontPath",    FieldKind::AssetRef },
		{ "AudioSource",        "m_audioPath",   FieldKind::AssetRef },
		{ "UIImage",            "m_color",       FieldKind::Color },
		{ "UIText",             "m_anchor",      FieldKind::Enum },
		{ "Joint2D",            "m_connectedBody", FieldKind::ComponentRef },
		{ "Joint2D",            "m_type",        FieldKind::Enum },
		{ "PhysicsSystem2D",    "m_gravity",     FieldKind::Vector2 },
		{ "UITextBox",          "m_characterLimit", FieldKind::UInt64 },
	};

	for (const auto& e : expects) {
		const TypeInfo* ti = TypeRegistry::Get(e.type);
		REQUIRE_MESSAGE(ti != nullptr, "类型未注册：" << e.type);
		const FieldInfo* f = findField(ti, e.field);
		REQUIRE_MESSAGE(f != nullptr, e.type << " 缺少字段 " << e.field);
		CHECK_MESSAGE(f->kind == e.kind,
			e.type << "::" << e.field << " kind 应为 " << FieldKindName(e.kind)
			       << "，实际 " << FieldKindName(f->kind));
		CHECK_MESSAGE(f->hasAccessors(),
			e.type << "::" << e.field << " 缺少访问器（字段会静默不序列化）");
	}
}

TEST_CASE("fieldkind: 不透明字段保持 Unknown 且无访问器") {
	SHIT_TEST_ENGINE_READY();

	// SDL_FRect（CameraComponent::m_viewportRatio）与 Sprite（SpriteRenderer::m_sprite）
	// 都是引擎里真实存在但不可序列化的字段：kind 必须 Unknown、访问器必须为空。
	// 若这里变红，说明 FieldKindOf 把某个不透明类型误判成了数字——那会按
	// 错误宽度读写，属内存破坏。
	const TypeInfo* cam = TypeRegistry::Get("CameraComponent");
	REQUIRE(cam != nullptr);
	const FieldInfo* vp = findField(cam, "m_viewportRatio");
	REQUIRE(vp != nullptr);
	CHECK(vp->kind == FieldKind::Unknown);
	CHECK_FALSE(vp->hasAccessors());

	const TypeInfo* spr = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(spr != nullptr);
	const FieldInfo* sprite = findField(spr, "m_sprite");
	REQUIRE(sprite != nullptr);
	CHECK(sprite->kind == FieldKind::Unknown);
	CHECK_FALSE(sprite->hasAccessors());

	// Component::m_owner 是 GameObject*，同样不透明
	const TypeInfo* comp = TypeRegistry::Get("Component");
	REQUIRE(comp != nullptr);
	const FieldInfo* owner = findField(comp, "m_owner");
	REQUIRE(owner != nullptr);
	CHECK(owner->kind == FieldKind::Unknown);
}

TEST_CASE("fieldkind: 访问器与 GetFieldPtr 直读结果一致（逐字段对拍）") {
	SHIT_TEST_ENGINE_READY();

	// 这是本次重构最关键的一条：访问器走成员指针，`GetFieldPtr` 走扫描器
	// 报告的 offset。两条路若分叉，序列化会读到**别的字段**——不崩溃、
	// 不报错，只是数据静默错位。所以对每个有访问器的字段逐一对拍。
	TransformComponent t;
	t.setPosition(Vector2{ 12.5f, -3.25f });
	t.setScale(Vector2{ 2.0f, 3.0f });
	t.setRotation(45.5f);

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);

	int compared = 0;
	for (const auto& f : ti->fields) {
		if (!f.hasAccessors() || f.kind == FieldKind::Unknown) continue;

		const FieldValue viaAccessor = f.ReadValue(&t);
		const FieldValue viaOffset   = ReadRawValue(f.GetFieldPtr(&t), f.kind);
		CHECK_MESSAGE(viaAccessor.kind == viaOffset.kind,
			ti->name << "::" << f.name << " 两条路径 kind 不符");

		// 按 kind 比较值（浮点用 Approx）
		switch (f.kind) {
		case FieldKind::Vector2:
			CHECK_MESSAGE(viaAccessor.vec2.x == doctest::Approx(viaOffset.vec2.x),
				ti->name << "::" << f.name << " x 分叉");
			CHECK_MESSAGE(viaAccessor.vec2.y == doctest::Approx(viaOffset.vec2.y),
				ti->name << "::" << f.name << " y 分叉");
			break;
		case FieldKind::Float:
			CHECK_MESSAGE(viaAccessor.asDouble() == doctest::Approx(viaOffset.asDouble()),
				ti->name << "::" << f.name << " 值分叉");
			break;
		default:
			CHECK_MESSAGE(viaAccessor.asInt64() == viaOffset.asInt64(),
				ti->name << "::" << f.name << " 值分叉");
			break;
		}
		++compared;
	}
	CHECK(compared >= 3);   // TransformComponent 的 pos/scale/rotation
}

TEST_CASE("fieldkind: 全类型扫描——有访问器的字段都能读写且 kind 与宽度自洽") {
	SHIT_TEST_ENGINE_READY();

	int withAccessors = 0;
	int unknownWithAccessor = 0;
	int sizeMismatch = 0;

	TypeRegistry::ForEach([&](const TypeInfo& ti) {
		for (const auto& f : ti.fields) {
			if (f.hasAccessors()) {
				++withAccessors;
				// 有访问器却 kind=Unknown 是自相矛盾的实现状态
				if (f.kind == FieldKind::Unknown) ++unknownWithAccessor;
				// 成员指针路径的 size 必须等于 kind 的名义宽度。
				// 容器/结构体例外：它们**没有**定长载荷（FieldKindSize 恒 0），
				// 宽度由宿主类型决定，由访问器负责真构造/真赋值。
				if (f.kind == FieldKind::Container || f.kind == FieldKind::Struct) continue;
				if (f.size != FieldKindSize(f.kind)) ++sizeMismatch;
			}
		}
	});

	CHECK(withAccessors > 50);        // 引擎内受支持字段总数远多于此
	CHECK(unknownWithAccessor == 0);
	CHECK(sizeMismatch == 0);
}

// ═══════════════════════════════════════════════════════════════
// FieldValue 的数值转换语义
// ═══════════════════════════════════════════════════════════════

TEST_CASE("fieldkind: FieldValue 数值归类与宽容转换") {
	CHECK(FieldValue::MakeBool(true).isIntegral());
	CHECK(FieldValue::MakeBool(true).isNumeric());
	CHECK_FALSE(FieldValue::MakeBool(true).isFloating());

	CHECK(FieldValue::MakeFloat(1.5f).isFloating());
	CHECK(FieldValue::MakeFloat(1.5f).isNumeric());
	CHECK_FALSE(FieldValue::MakeFloat(1.5f).isIntegral());

	CHECK_FALSE(FieldValue::MakeString("x").isNumeric());
	CHECK_FALSE(FieldValue::MakeVector2(Vector2{}).isNumeric());

	// 整型 → 浮点、浮点 → 整型都要能取到值（旧存档宽容）
	CHECK(FieldValue::MakeInt32(7).asDouble() == doctest::Approx(7.0));
	CHECK(FieldValue::MakeFloat(7.9f).asInt64() == 7);
	CHECK(FieldValue::MakeBool(true).asInt64() == 1);
	CHECK(FieldValue::MakeUInt64(18000000000000000000ull).asUInt64()
	      == 18000000000000000000ull);
}

TEST_CASE("fieldkind: 数值字段接受旧存档里的另一种数值形状") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);
	const FieldInfo* rot = findField(ti, "m_rotation");
	REQUIRE(rot != nullptr);

	// 旧存档里整数 45 写进 float 字段必须能恢复（不能因为 kind 不同就丢弃）
	TransformComponent t;
	t.setRotation(0.0f);
	CHECK(FieldCodec::FromJson(*rot, &t, nlohmann::json(45)));
	CHECK(t.getRotation() == doctest::Approx(45.0f));

	// 字符串写 float 字段仍然拒绝
	CHECK_FALSE(FieldCodec::FromJson(*rot, &t, nlohmann::json("nope")));
	CHECK(t.getRotation() == doctest::Approx(45.0f));
}

// ═══════════════════════════════════════════════════════════════
// Phase 1.7：AssetRef（资产引用）
// ═══════════════════════════════════════════════════════════════

TEST_CASE("fieldkind: AssetRef 与 String 宽度相同且读写对称") {
	SHIT_TEST_ENGINE_READY();

	// 这是 1.7 最容易出错的地方：AssetRef 只是**字段级**语义标签，载荷就是
	// std::string。如果宽度漏了（FieldKindSize 返回 0），MakeRawFieldAccessors
	// 的宽度守卫会拒绝建访问器 → 资产字段静默不再落盘；
	// 如果 ReadRawValue 给值打了 AssetRef 标记，FieldValueToNative<std::string>
	// 只认 String，会拒绝写回 → 读得出写不回。
	CHECK(FieldKindSize(FieldKind::AssetRef) == sizeof(std::string));
	CHECK(FieldKindSize(FieldKind::AssetRef) == FieldKindSize(FieldKind::String));

	const TypeInfo* ti = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(ti != nullptr);
	const FieldInfo* tex = findField(ti, "m_texturePath");
	REQUIRE(tex != nullptr);
	CHECK(tex->kind == FieldKind::AssetRef);
	CHECK(tex->hasAccessors());   // 宽度守卫必须放行

	SpriteRenderer sr;
	REQUIRE(tex->WriteValue(&sr, FieldValue::MakeString("Assets/hero.png")));
	const FieldValue v = tex->ReadValue(&sr);
	// 值的 kind 是 String，不是 AssetRef（语义在 FieldInfo::kind 上）
	CHECK(v.kind == FieldKind::String);
	CHECK(v.str == "Assets/hero.png");
}

TEST_CASE("fieldkind: AssetRef 字段的 JSON 形状与 String 完全一致") {
	SHIT_TEST_ENGINE_READY();

	// 1.7 之前这些字段本来就是普通字符串落盘，因此必须继续接受同形状 JSON——
	// 否则升级引擎后所有旧 .scene 的资产字段全部读不回来。
	const TypeInfo* ti = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(ti != nullptr);
	const FieldInfo* tex = findField(ti, "m_texturePath");
	REQUIRE(tex != nullptr);

	SpriteRenderer sr;
	auto j = FieldCodec::ToJson(*tex, &sr);
	REQUIRE(j.is_string());

	CHECK(FieldCodec::FromJson(*tex, &sr, nlohmann::json("resource/grass.png")));
	CHECK(FieldCodec::ToJson(*tex, &sr).get<std::string>() == "resource/grass.png");

	// 非字符串仍然拒绝（不能因为"是资产字段"就放宽形状校验）
	CHECK_FALSE(FieldCodec::FromJson(*tex, &sr, nlohmann::json(42)));
	CHECK(FieldCodec::ToJson(*tex, &sr).get<std::string>() == "resource/grass.png");
}

TEST_CASE("fieldkind: 只有声明了 assetType 的字符串字段被提升为 AssetRef") {
	SHIT_TEST_ENGINE_READY();

	// 提升是**元数据驱动**的，不是"所有字符串都算资产"。
	// UIText::m_text（纯文本内容）没有 assetType → 必须仍是普通 String。
	const TypeInfo* ui = TypeRegistry::Get("UIText");
	REQUIRE(ui != nullptr);
	const FieldInfo* text = findField(ui, "m_text");
	REQUIRE(text != nullptr);
	CHECK(text->kind == FieldKind::String);

	// 同时它自己的 m_fontPath 声明了 assetType → 是 AssetRef
	const FieldInfo* font = findField(ui, "m_fontPath");
	REQUIRE(font != nullptr);
	CHECK(font->kind == FieldKind::AssetRef);
}

TEST_CASE("fieldkind: AssetType 的后缀表覆盖对应扩展名") {
	CHECK(AssetTypeSuffixes(AssetType::Texture).find("png") != std::string_view::npos);
	CHECK(AssetTypeSuffixes(AssetType::Audio).find("wav") != std::string_view::npos);
	CHECK(AssetTypeSuffixes(AssetType::Font).find("ttf") != std::string_view::npos);
	CHECK(AssetTypeSuffixes(AssetType::Animation) == "anim");
	CHECK(AssetTypeSuffixes(AssetType::Scene) == "scene");
	CHECK(AssetTypeSuffixes(AssetType::Prefab) == "prefab");
	// None / Any 没有默认后缀（Any = 任意资产，导出时不做扩展名过滤）
	CHECK(AssetTypeSuffixes(AssetType::None).empty());
	CHECK(AssetTypeSuffixes(AssetType::Any).empty());

	CHECK(AssetTypeName(AssetType::Texture) == "Texture");
	CHECK(AssetTypeName(AssetType::None) == "None");
}
