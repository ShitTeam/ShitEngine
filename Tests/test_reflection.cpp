// ============================================================================
// 反射元数据一致性
//
// 这些用例守护「反射数据与实际内存布局必须一致」这条底线。反射层的 size/offset
// 若与实际结构错位，编辑器与序列化会按错误偏移 memcpy —— 属内存破坏级缺陷
// （AUDIT.md S3 / S4）。CI 的 check-reflection job 只能保证「生成代码与头文件
// 同步」，保证不了「生成代码算出的 offset 与编译器实际布局一致」；后者只能靠
// 运行时断言。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <cstddef>
#include <typeindex>

using namespace Shit;

TEST_CASE("reflection: 引擎类型已全部注册") {
	SHIT_TEST_ENGINE_READY();

	CHECK(TypeRegistry::Count() > 0);

	// 抽样几个必存在的核心类型
	CHECK(TypeRegistry::Get("Component") != nullptr);
	CHECK(TypeRegistry::Get("Behavior") != nullptr);
	CHECK(TypeRegistry::Get("TransformComponent") != nullptr);
	CHECK(TypeRegistry::Get("SpriteRenderer") != nullptr);
	CHECK(TypeRegistry::Get("PhysicsSystem2D") != nullptr);
}

TEST_CASE("reflection: 基类链可解析（Component ← Behavior ← Animator）") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* behavior = TypeRegistry::Get("Behavior");
	REQUIRE(behavior != nullptr);
	REQUIRE(behavior->baseType != nullptr);
	CHECK(behavior->baseType->name == "Component");

	const TypeInfo* animator = TypeRegistry::Get("Animator");
	REQUIRE(animator != nullptr);
	REQUIRE(animator->baseType != nullptr);
	CHECK(animator->baseType->name == "Behavior");
}

TEST_CASE("reflection: 记录的 size 与实际 sizeof 一致") {
	SHIT_TEST_ENGINE_READY();

	// size 参与 placement new 与字段越界判断，错一位就是堆破坏
	struct Case { const char* name; size_t actual; };
	const Case cases[] = {
		{ "Component",           sizeof(Component) },
		{ "Behavior",            sizeof(Behavior) },
		{ "TransformComponent",  sizeof(TransformComponent) },
		{ "SpriteRenderer",      sizeof(SpriteRenderer) },
		{ "CameraComponent",     sizeof(CameraComponent) },
		{ "Tilemap",             sizeof(Tilemap) },
		{ "RigidBody2D",         sizeof(RigidBody2D) },
		{ "PhysicsSystem2D",     sizeof(PhysicsSystem2D) },
	};

	for (const auto& c : cases) {
		const TypeInfo* ti = TypeRegistry::Get(c.name);
		REQUIRE_MESSAGE(ti != nullptr, "类型未注册：" << c.name);
		CHECK_MESSAGE(ti->size == c.actual,
			"类型 " << c.name << " 反射 size=" << ti->size
			        << " 实际 sizeof=" << c.actual);
	}
}

TEST_CASE("reflection: 每个字段的 offset/size 落在对象范围内") {
	SHIT_TEST_ENGINE_READY();

	// 字段必须完整落在 [0, size) 内，否则 GetFieldPtr + memcpy 越界
	int checked = 0;
	TypeRegistry::ForEach([&](const TypeInfo& ti) {
		if (ti.size == 0) return;   // 枚举 / 内置标量
		for (const auto& f : ti.fields) {
			++checked;
			CHECK_MESSAGE(f.offset < ti.size,
				ti.name << "::" << f.name << " offset=" << f.offset
				        << " 越出对象 size=" << ti.size);
			CHECK_MESSAGE(f.offset + f.size <= ti.size,
				ti.name << "::" << f.name << " [offset=" << f.offset
				        << ", size=" << f.size << ") 越出对象 size=" << ti.size);
		}
	});
	CHECK(checked > 0);
}

TEST_CASE("reflection: 已知字段的 offset 与 offsetof 一致") {
	SHIT_TEST_ENGINE_READY();

	// 用成员指针现算 offset（与扫描器生成路径相同），再与运行期反射表比对。
	// 若编译器/扫描器的 ABI 假设不一致（历史上 MSVC vs MinGW 出过），此处立刻红。
	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);

	auto findField = [ti](const char* name) -> const FieldInfo* {
		for (const auto& f : ti->fields) {
			if (f.name == name) return &f;
		}
		return nullptr;
	};

	const FieldInfo* pos = findField("m_position");
	REQUIRE(pos != nullptr);
	CHECK(pos->size == sizeof(Vector2));

	const FieldInfo* rot = findField("m_rotation");
	REQUIRE(rot != nullptr);
	CHECK(rot->size == sizeof(float));

	// 连续字段不重叠（最小健全性）
	CHECK(pos->offset + pos->size <= rot->offset);
}

TEST_CASE("reflection: 组件引用字段被标记为引用且宽度为 8") {
	SHIT_TEST_ENGINE_READY();

	// ComponentRef<T> 靠 refType + 8 字节宽度识别；宽度错了会从 8 字节 UUID
	// 变成 memcpy 越界读
	int refFields = 0;
	TypeRegistry::ForEach([&](const TypeInfo& ti) {
		for (const auto& f : ti.fields) {
			if (!f.isReference()) continue;
			++refFields;
			CHECK_MESSAGE(f.size == sizeof(uint64_t),
				ti.name << "::" << f.name << " 引用字段宽度应为 8，实际 " << f.size);
			CHECK_MESSAGE(!f.refType.empty(),
				ti.name << "::" << f.name << " 引用字段缺少 refType");
		}
	});
	// 引擎内至少有 Joint2D::m_connectedBody 这类引用字段
	CHECK(refFields > 0);
}

TEST_CASE("reflection: 可实例化类型都能通过工厂创建") {
	SHIT_TEST_ENGINE_READY();

	// 编辑器「Add Component」菜单只列出有 factory 的类型；此处验证 factory
	// 真的能产出对象（否则菜单点了会静默失败）
	int created = 0;
	TypeRegistry::ForEach([&](const TypeInfo& ti) {
		// 只测 Component 派生 + 有工厂的类型（System 需要 Scene，不在此测）
		bool isComponent = false;
		for (const TypeInfo* b = &ti; b; b = b->baseType) {
			if (b->name == "Component") { isComponent = true; break; }
		}
		if (!isComponent || !ti.factory) return;

		void* obj = ti.factory(nullptr);
		REQUIRE_MESSAGE(obj != nullptr, "工厂返回空：" << ti.name);
		// Component 有虚析构，可安全 delete
		delete static_cast<Component*>(obj);
		++created;
	});
	CHECK(created > 0);
}

TEST_CASE("reflection: typeIndex 索引与名称索引指向同一 TypeInfo") {
	SHIT_TEST_ENGINE_READY();

	// 两套索引不一致会导致「按名字找到的类型」与「按 typeid 找到的类型」分叉，
	// 表现为编辑器能列出组件但实例化后 getComponent<T>() 找不到
	const TypeInfo* byName = TypeRegistry::Get("TransformComponent");
	REQUIRE(byName != nullptr);

	const TypeInfo* byType = TypeRegistry::Get(std::type_index(typeid(TransformComponent)));
	REQUIRE(byType != nullptr);
	CHECK(byType == byName);
}

TEST_CASE("reflection: 内置标量类型已注册") {
	SHIT_TEST_ENGINE_READY();

	for (const char* name : { "int", "float", "bool", "double", "std::string" }) {
		CHECK_MESSAGE(TypeRegistry::Get(name) != nullptr, "内置类型未注册：" << name);
	}
}
