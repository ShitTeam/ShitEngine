// ============================================================================
// FieldCodec —— 反射字段 ↔ JSON 的唯一编解码入口
//
// 这些用例是「合并两份白名单」这次重构的安全网：重构前 Prefab.cpp 与
// SceneSerializer.cpp 各有一份，容错策略还不一致；合并后必须保证：
//   - 每个支持的类型都能往返；
//   - 不支持的类型安全跳过（不写坏内存、不抛异常）；
//   - 类型/宽度不匹配时一律拒绝，绝不 memcpy 越界。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <cstring>

using namespace Shit;

namespace {

	// 逐个测试用的「宿主结构 + 字段元数据」，不依赖扫描器生成代码，
	// 从而可以覆盖引擎里没有的字段形态（如退化类型）。
	struct FieldFixture {
		float       f = 1.5f;
		int         i = -7;
		bool        b = true;
		double      d = 2.5;
		std::string s = "hello";
		Vector2     v{ 3.0f, 4.0f };
		Color       c{ 10, 20, 30, 40 };
		uint64_t    uuid = 0xAABBCCDDEEFF0011ull;
		int32_t     e = 2;
	};

	const FieldInfo* findField(const TypeInfo* ti, const char* name) {
		if (!ti) return nullptr;
		for (const auto& f : ti->fields) {
			if (f.name == name) return &f;
		}
		return nullptr;
	}

} // namespace

TEST_CASE("fieldcodec: 类型名归一化去掉 Shit:: 前缀") {
	CHECK(FieldCodec::NormalizeTypeName("Shit::Vector2") == "Vector2");
	CHECK(FieldCodec::NormalizeTypeName("Vector2") == "Vector2");
	CHECK(FieldCodec::NormalizeTypeName("std::string") == "std::string");
	CHECK(FieldCodec::NormalizeTypeName("") == "");
}

TEST_CASE("fieldcodec: 浮点/整数/布尔往返") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);

	TransformComponent t;
	t.setRotation(45.5f);

	const FieldInfo* rot = findField(ti, "m_rotation");
	REQUIRE(rot != nullptr);

	auto j = FieldCodec::ToJson(*rot, &t);
	REQUIRE(j.is_number());
	CHECK(j.get<float>() == doctest::Approx(45.5f));

	t.setRotation(0.0f);
	CHECK(FieldCodec::FromJson(*rot, &t, j));
	CHECK(t.getRotation() == doctest::Approx(45.5f));
}

TEST_CASE("fieldcodec: Vector2 以 [x, y] 数组往返") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);
	const FieldInfo* pos = findField(ti, "m_position");
	REQUIRE(pos != nullptr);

	TransformComponent t;
	t.setPosition(Vector2{ 12.5f, -3.25f });

	auto j = FieldCodec::ToJson(*pos, &t);
	REQUIRE(j.is_array());
	REQUIRE(j.size() == 2);
	CHECK(j[0].get<float>() == doctest::Approx(12.5f));
	CHECK(j[1].get<float>() == doctest::Approx(-3.25f));

	t.setPosition(Vector2{ 0.0f, 0.0f });
	CHECK(FieldCodec::FromJson(*pos, &t, j));
	CHECK(t.getPosition().x == doctest::Approx(12.5f));
	CHECK(t.getPosition().y == doctest::Approx(-3.25f));
}

TEST_CASE("fieldcodec: 字符串字段往返（如纹理路径）") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(ti != nullptr);
	const FieldInfo* path = findField(ti, "m_texturePath");
	REQUIRE(path != nullptr);
	CHECK(path->size == sizeof(std::string));

	SpriteRenderer sr;
	// 直接写字段（模拟编辑器/反序列化的直写路径）
	*static_cast<std::string*>(path->GetFieldPtr(&sr)) = "Assets/hero.png";

	auto j = FieldCodec::ToJson(*path, &sr);
	REQUIRE(j.is_string());
	CHECK(j.get<std::string>() == "Assets/hero.png");

	*static_cast<std::string*>(path->GetFieldPtr(&sr)) = "";
	CHECK(FieldCodec::FromJson(*path, &sr, j));
	CHECK(*static_cast<std::string*>(path->GetFieldPtr(&sr)) == "Assets/hero.png");
}

TEST_CASE("fieldcodec: ComponentRef 引用字段以 UUID 数值往返") {
	SHIT_TEST_ENGINE_READY();

	// Joint2D::m_connectedBody 是 ComponentRef<RigidBody2D>，8 字节 UUID
	const TypeInfo* ti = TypeRegistry::Get("Joint2D");
	REQUIRE(ti != nullptr);

	const FieldInfo* ref = nullptr;
	for (const auto& f : ti->fields) {
		if (f.isReference()) { ref = &f; break; }
	}
	REQUIRE(ref != nullptr);

	Joint2D joint;
	const uint64_t target = 0x1122334455667788ull;
	std::memcpy(ref->GetFieldPtr(&joint), &target, sizeof(target));

	auto j = FieldCodec::ToJson(*ref, &joint);
	REQUIRE(j.is_number_unsigned());
	CHECK(j.get<uint64_t>() == target);

	const uint64_t zero = 0;
	std::memcpy(ref->GetFieldPtr(&joint), &zero, sizeof(zero));
	CHECK(FieldCodec::FromJson(*ref, &joint, j));
	uint64_t back = 0;
	std::memcpy(&back, ref->GetFieldPtr(&joint), sizeof(back));
	CHECK(back == target);
}

TEST_CASE("fieldcodec: 类型不匹配时返回 false 且不修改字段（不抛异常）") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);
	const FieldInfo* rot = findField(ti, "m_rotation");
	REQUIRE(rot != nullptr);

	TransformComponent t;
	t.setRotation(11.0f);

	// 用字符串去写 float 字段：必须拒绝，而不是抛 nlohmann 异常
	CHECK_FALSE(FieldCodec::FromJson(*rot, &t, nlohmann::json("not a number")));
	CHECK(t.getRotation() == doctest::Approx(11.0f));   // 原值不变

	// Vector2 收到 1 元素数组也必须拒绝（否则读 j[1] 越界）
	const FieldInfo* pos = findField(ti, "m_position");
	REQUIRE(pos != nullptr);
	TransformComponent t2;
	t2.setPosition(Vector2{ 5.0f, 6.0f });
	CHECK_FALSE(FieldCodec::FromJson(*pos, &t2, nlohmann::json::array({ 1.0f })));
	CHECK(t2.getPosition().x == doctest::Approx(5.0f));
	CHECK(t2.getPosition().y == doctest::Approx(6.0f));
}

TEST_CASE("fieldcodec: null 输入被安全拒绝") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);
	const FieldInfo* rot = findField(ti, "m_rotation");
	REQUIRE(rot != nullptr);

	TransformComponent t;
	t.setRotation(3.0f);
	CHECK_FALSE(FieldCodec::FromJson(*rot, &t, nlohmann::json()));
	CHECK(t.getRotation() == doctest::Approx(3.0f));
}

TEST_CASE("fieldcodec: 退化类型（标称 int 但实际 24 字节的容器）不被 4 字节误写") {
	// 这是审计 S3 的复现：libclang 解析 std::vector 失败时 typeName 退化为 "int"，
	// 但 size 保留真实值（24）。旧实现按 typeName 判断会按 4 字节 memcpy，
	// 直接损坏对象。合并后的 FieldCodec 必须靠 size 守卫拒绝。
	alignas(8) unsigned char buffer[64] = {};
	std::memset(buffer, 0xCD, sizeof(buffer));

	FieldInfo fake;
	fake.name = "m_container";
	fake.offset = 0;
	fake.size = 24;              // 真实容器大小
	fake.typeName = "int";       // libclang 退化后的错误拼写

	// 读：不得解引用为 int（4 字节）；落到「未知宽度」分支
	auto j = FieldCodec::ToJson(fake, buffer);
	CHECK(j.is_null());

	// 写：必须拒绝，且缓冲区一个字节都不能被改
	const auto before = std::vector<unsigned char>(buffer, buffer + sizeof(buffer));
	CHECK_FALSE(FieldCodec::FromJson(fake, buffer, nlohmann::json(1234)));
	CHECK(std::memcmp(before.data(), buffer, sizeof(buffer)) == 0);
}

TEST_CASE("fieldcodec: 未知 4 字节类型按 int32 往返（枚举兼容）") {
	alignas(4) unsigned char buffer[8] = {};
	int32_t enumValue = 2;
	std::memcpy(buffer, &enumValue, sizeof(enumValue));

	FieldInfo fake;
	fake.name = "m_state";
	fake.offset = 0;
	fake.size = 4;
	fake.typeName = "SomeEnum";

	auto j = FieldCodec::ToJson(fake, buffer);
	REQUIRE(j.is_number_integer());
	CHECK(j.get<int32_t>() == 2);

	int32_t other = 0;
	CHECK(FieldCodec::FromJson(fake, buffer, nlohmann::json(7)));
	std::memcpy(&other, buffer, sizeof(other));
	CHECK(other == 7);
}

TEST_CASE("fieldcodec: ShouldSerialize 尊重 readOnly 与 serializeAlways") {
	FieldInfo plain;
	plain.name = "a";
	CHECK(FieldCodec::ShouldSerialize(plain));

	FieldInfo readOnlyField;
	readOnlyField.name = "b";
	readOnlyField.meta.push_back(FieldMeta{ .readOnly = true });
	CHECK_FALSE(FieldCodec::ShouldSerialize(readOnlyField));

	// 序列化载体字段：readOnly 但仍需落盘（Tilemap::m_gridData 曾因此丢全部瓦片）
	FieldInfo carrier;
	carrier.name = "m_gridData";
	carrier.meta.push_back(FieldMeta{ .readOnly = true, .serializeAlways = true });
	CHECK(FieldCodec::ShouldSerialize(carrier));
}

TEST_CASE("fieldcodec: readOnly 字段默认不落盘（Prefab::Capture 语义）") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("Component");
	REQUIRE(ti != nullptr);

	// Component::m_owner / m_isRegistered 标了 readOnly，属运行时派生状态
	const FieldInfo* owner = findField(ti, "m_owner");
	REQUIRE(owner != nullptr);
	CHECK_FALSE(FieldCodec::ShouldSerialize(*owner));

	// 但 Component 的 m_uuid 标的是 SHIT_META(Disable)——不入反射，故不存在于此
	CHECK(findField(ti, "m_uuid") == nullptr);
}

TEST_CASE("fieldcodec: 序列化载体字段（serializeAlways）确实落盘") {
	SHIT_TEST_ENGINE_READY();

	// Tilemap::m_tiles 是 Phase 1.6 的容器字段，标了
	// SHIT_META(({... .readOnly = true})) + serializeAlways —— 必须能落盘，
	// 否则每次保存丢全部瓦片（审计 S1，Critical 的同类缺陷）。
	// readOnly 的语义只是"检查器不提供编辑控件"，不该决定是否落盘。
	const TypeInfo* ti = TypeRegistry::Get("Tilemap");
	REQUIRE(ti != nullptr);
	const FieldInfo* tiles = findField(ti, "m_tiles");
	REQUIRE(tiles != nullptr);
	CHECK(tiles->kind == FieldKind::Container);
	CHECK(tiles->hasAccessors());   // 容器必须走专用访问器（不能是裸内存）
	CHECK(FieldCodec::ShouldSerialize(*tiles));
}

TEST_CASE("fieldcodec: vector<int> 容器往返（Tilemap 瓦片网格）") {
	SHIT_TEST_ENGINE_READY();

	// Phase 1.6 的核心收益：瓦片网格不再走「string 载体 + 手写解析」，
	// 而是直接作为容器字段往返 JSON 数组。这条用例锁死"容器真的能存能读"。
	const TypeInfo* ti = TypeRegistry::Get("Tilemap");
	REQUIRE(ti != nullptr);
	const FieldInfo* tiles = findField(ti, "m_tiles");
	REQUIRE(tiles != nullptr);

	Tilemap tm;
	tm.setGridSize(3, 2);
	tm.setTile(0, 0, 5);
	tm.setTile(2, 1, 7);

	const auto j = FieldCodec::ToJson(*tiles, &tm);
	REQUIRE(j.is_array());
	CHECK(j.size() == 6);            // 3×2
	CHECK(j[0].get<int>() == 5);     // (0,0)
	CHECK(j[1].get<int>() == -1);    // (1,0) 空
	CHECK(j[5].get<int>() == 7);     // (2,1) = row 1 * 3 + col 2

	// 读回：清空后从 JSON 恢复，必须逐格一致
	Tilemap tm2;
	tm2.setGridSize(3, 2);
	CHECK(FieldCodec::FromJson(*tiles, &tm2, j));
	CHECK(tm2.getTile(0, 0) == 5);
	CHECK(tm2.getTile(1, 0) == -1);
	CHECK(tm2.getTile(2, 1) == 7);
}

TEST_CASE("fieldcodec: 容器字段拒绝形状不匹配的 JSON") {
	SHIT_TEST_ENGINE_READY();

	// 容器只接受数组。收到对象/字符串/数字时必须拒绝且**不改动**原容器——
	// 否则一次坏的 .scene 编辑就把瓦片全清空。
	const TypeInfo* ti = TypeRegistry::Get("Tilemap");
	REQUIRE(ti != nullptr);
	const FieldInfo* tiles = findField(ti, "m_tiles");
	REQUIRE(tiles != nullptr);

	Tilemap tm;
	tm.setGridSize(2, 2);
	tm.setTile(0, 0, 3);

	CHECK_FALSE(FieldCodec::FromJson(*tiles, &tm, nlohmann::json("not an array")));
	CHECK(tm.getTile(0, 0) == 3);   // 原值不变

	CHECK_FALSE(FieldCodec::FromJson(*tiles, &tm, nlohmann::json::object()));
	CHECK(tm.getTile(0, 0) == 3);

	// 数组里混入非数值元素：逐元素转换失败 → 整体拒绝（不留半新半旧）
	CHECK_FALSE(FieldCodec::FromJson(*tiles, &tm,
		nlohmann::json::array({ 1, "oops", 2 })));
	CHECK(tm.getTile(0, 0) == 3);
}
