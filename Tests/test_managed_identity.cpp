// ============================================================================
// 托管脚本组件的类型身份（Phase 3.2）
//
// 这组用例守护「一个 C++ 类服务 N 个托管脚本类型」这条**唯一**新增的架构
// 前提。它守的不是某个功能，而是 C# 脚本能不能同时挂两个不同类：
//
//   - 若身份仍由 `typeid(*comp)` 决定 → 所有托管脚本拿到同一个 typeId，
//     `GameObject` 的组件容器是 `unordered_map<typeId, ...>`，于是同一对象上
//     挂第二个脚本时**前者被静默替换**（没有报错，行为全错）。
//   - 若 `.scene` 里的 type 写成 `"ManagedComponent"` → 重开场景后脚本全变
//     基类，`[Export]` 字段一个都恢复不出来。
//   - 若 `getTypeInfo()` 与 `getTypeId()` 不一致 → `removeComponentById` 找不到
//     自己（组件移不掉、但也没人报错）。
//
// 全部用例只依赖反射表与对象模型，不依赖 .NET 运行时、不碰 SDL/窗口。
// 这是刻意的：CI 四平台跑，其中三个没有 .NET —— 而这条身份不变量正是
// **最该在没有 .NET 的环境里被钉住**的部分（它一旦破了，只有装 .NET 的人
// 才看得见症状）。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <string>
#include <vector>

using namespace Shit;

namespace {

/// 造一个"托管脚本类型"的 `TypeInfo`：无 C++ 模板类型、无 RTTI 身份，
/// 只有名字 + typeId + factory 产出 `ManagedComponent` 代理。
///
/// 为什么不做成真的 `ManagedComponent`：那需要脚本宿主 DLL 已加载
/// （要 .NET）。这里验证的是**身份通道本身**，与实例怎么来的无关——
/// 而身份通道是唯一会影响所有下游（Prefab / Inspector / CApi）的部分。
struct FakeScriptType {
	std::string name;
	uint32_t    typeId = 0;
};

FakeScriptType registerFakeScriptType(const char* name) {
	const std::string unique = std::string("TestScript_") + name;

	TypeInfo info;
	info.name = unique;
	info.qualifiedName = std::string("TestGame.") + name;
	info.size = sizeof(Component);   // 占位，托管组件不用它
	// 刻意不填 typeIndex：保持 `typeid(nullptr)` —— 托管类型没有 C++ RTTI 身份。
	TypeRegistry::Register(std::move(info));

	const TypeInfo* ti = TypeRegistry::Get(unique);
	REQUIRE(ti != nullptr);
	return FakeScriptType{ unique, ti->typeId };
}

} // namespace

TEST_CASE("managed: 不同脚本类型必须拿到不同 typeId") {
	SHIT_TEST_ENGINE_READY();

	const auto a = registerFakeScriptType("A");
	const auto b = registerFakeScriptType("B");

	// 这是整条链的地基：两个名字不同的托管类型必须是两个类型。
	CHECK(a.typeId != 0);
	CHECK(b.typeId != 0);
	CHECK(a.typeId != b.typeId);

	// 按名查得到、按 ID 查得到，且互相指向同一个 TypeInfo
	const TypeInfo* ta = TypeRegistry::Get(a.name);
	const TypeInfo* tb = TypeRegistry::Get(b.name);
	REQUIRE(ta != nullptr);
	REQUIRE(tb != nullptr);
	CHECK(ta->typeId == a.typeId);
	CHECK(tb->typeId == b.typeId);
	CHECK(TypeRegistry::GetById(a.typeId) == ta);
	CHECK(TypeRegistry::GetById(b.typeId) == tb);
}

TEST_CASE("managed: 托管类型没有 C++ RTTI 身份，按 type_index 查必须落空") {
	SHIT_TEST_ENGINE_READY();

	const auto t = registerFakeScriptType("NoRtti");
	const TypeInfo* ti = TypeRegistry::Get(t.name);
	REQUIRE(ti != nullptr);

	// 托管类型的 `typeIndex` 必须保持 `typeid(nullptr)`。
	// 若有人给它填了个假值，`TypeRegistry::Get(type_index)` 会命中别的类型，
	// 于是"按 RTTI 查组件"这条老路径会返回错的东西 —— 静默串类型。
	CHECK(ti->typeIndex == std::type_index(typeid(nullptr)));

	// 而按名/按 ID 查必须正常（这是托管组件唯一的身份通道）
	CHECK(TypeRegistry::GetById(t.typeId) == ti);
}

TEST_CASE("managed: 组件身份必须走 getTypeInfo 而不是 RTTI") {
	SHIT_TEST_ENGINE_READY();

	// 原生组件的 `getTypeInfo()` 与 RTTI 查表必须是同一个结果 ——
	// 这条保护"改身份来源"这个重构没有改变原生组件的行为。
	Scene scene("TypeInfoIdentity");
	auto* go = scene.createGameObject("obj");
	REQUIRE(go != nullptr);
	auto* transform = go->addComponent<TransformComponent>();
	REQUIRE(transform != nullptr);

	const TypeInfo* viaVirtual = transform->getTypeInfo();
	const TypeInfo* viaRtti    = TypeRegistry::Get(std::type_index(typeid(*transform)));
	REQUIRE(viaVirtual != nullptr);
	REQUIRE(viaRtti != nullptr);
	CHECK(viaVirtual == viaRtti);
	CHECK(viaVirtual->typeId == transform->getTypeId());

	// `ComponentTypeIdOf` 必须与挂载时写入的 `m_typeId` 一致 ——
	// 不一致就意味着 `removeComponentById(getTypeId())` 找不到自己。
	CHECK(ComponentTypeIdOf(transform) == transform->getTypeId());
}

TEST_CASE("managed: getTypeId 未写入时 ComponentTypeIdOf 仍给出非零 ID") {
	SHIT_TEST_ENGINE_READY();

	// 组件可以在挂载之前被问类型（编辑器早期初始化、测试夹具）。
	// 此时 `m_typeId` 还是 0，但身份必须已经可用 —— 否则"挂载前算 ID"
	// 与"挂载后算 ID"会得到两个不同值，组件容器键就会错位。
	TransformComponent orphan;
	const uint32_t id = ComponentTypeIdOf(&orphan);
	CHECK(id != 0);
	CHECK(id == TypeRegistry::TypeIdOf<TransformComponent>());

	// 空指针是合法输入（返回 0，不是崩溃）
	CHECK(ComponentTypeIdOf(nullptr) == 0);
}

TEST_CASE("managed: 组件类型名解析用于跨语言 GetComponent") {
	SHIT_TEST_ENGINE_READY();

	// C# 侧 `GetComponent<T>()` 的类型校验通道是「按 UUID 取类型名」。
	// 这里验证引擎能给出**裸名**（与 C# `ComponentTypeNames` 同形），
	// 因为托管侧拿到裸名才能映射回自己的包装类。
	Scene scene("TypeNameResolve");
	auto* go = scene.createGameObject("obj");
	REQUIRE(go != nullptr);
	auto* sr = go->addComponent<SpriteRenderer>();
	REQUIRE(sr != nullptr);

	const TypeInfo* ti = sr->getTypeInfo();
	REQUIRE(ti != nullptr);
	CHECK(ti->name == "SpriteRenderer");
	// 限定名与裸名都要能查到同一个类型（.scene 兼容 + 精确寻址）
	CHECK(TypeRegistry::Get(ti->qualifiedName) == ti);
	CHECK(TypeRegistry::Get(ti->name) == ti);
}
