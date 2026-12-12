// ============================================================================
// 类型身份（Phase 1.1 / 1.2 / 1.3）
//
// 这组用例守护「类型身份必须与语言、编译器、注册顺序无关」这条地基约束。
// 它守的不是某个功能，而是**C# 脚本支持能否成立**：
//   - 若 typeId 会随注册顺序变化 → 同一份 .scene 在不同启动顺序下解析出不同组件；
//   - 若 typeId 会被复用 → 插件卸载重载后，旧存档的组件会串成别的类；
//   - 若容器键退回 type_index → 托管组件（无 C++ RTTI）永远无法挂载。
//
// 全部用例只依赖反射表与对象模型，不碰 SDL/窗口，可在 headless CI 跑。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <set>
#include <string>
#include <vector>

using namespace Shit;

TEST_CASE("typeid: 每个已注册类型都有非零稳定 ID") {
	SHIT_TEST_ENGINE_READY();

	int checked = 0;
	TypeRegistry::ForEach([&](const TypeInfo& ti) {
		++checked;
		CHECK_MESSAGE(ti.typeId != 0, "类型 " << ti.qualifiedName << " 没有分配 typeId");
		CHECK_MESSAGE(ti.hasTypeId(), "类型 " << ti.qualifiedName << " hasTypeId() 为 false");
	});
	CHECK(checked > 0);
}

TEST_CASE("typeid: 已注册类型之间 ID 互不相同") {
	SHIT_TEST_ENGINE_READY();

	// ID 冲突 = 两个不同类型共用一个组件容器槽位，后挂的会覆盖先挂的
	std::set<uint32_t> seen;
	std::vector<std::string> duplicates;
	TypeRegistry::ForEach([&](const TypeInfo& ti) {
		if (ti.typeId == 0) return;
		if (!seen.insert(ti.typeId).second) {
			duplicates.push_back(ti.qualifiedName);
		}
	});
	CHECK_MESSAGE(duplicates.empty(),
		"存在重复 typeId 的类型（第一个：" << (duplicates.empty() ? "" : duplicates.front()) << "）");
}

TEST_CASE("typeid: 核心组件类型的 ID 稳定可反查") {
	SHIT_TEST_ENGINE_READY();

	// 按名取到的 ID 必须能按 ID 取回同一个 TypeInfo 对象（地址相等）
	const char* names[] = {
		"TransformComponent", "SpriteRenderer", "CameraComponent",
		"Behavior", "Tilemap", "RigidBody2D",
	};
	for (const char* name : names) {
		const TypeInfo* byName = TypeRegistry::Get(name);
		REQUIRE_MESSAGE(byName != nullptr, "类型未注册：" << name);
		REQUIRE_MESSAGE(byName->typeId != 0, "类型没有 typeId：" << name);

		const TypeInfo* byId = TypeRegistry::GetById(byName->typeId);
		CHECK_MESSAGE(byId == byName,
			"按 ID 反查与按名查询不是同一对象：" << name
				<< "（byName=" << byName << " byId=" << byId << "）");
	}
}

TEST_CASE("typeid: GetById(0) 返回空（0 保留为无效 ID）") {
	SHIT_TEST_ENGINE_READY();

	CHECK(TypeRegistry::GetById(0) == nullptr);
}

TEST_CASE("typeid: 模板入口 TypeIdOf<T>() 与注册表一致") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);
	CHECK(TypeRegistry::TypeIdOf<TransformComponent>() == ti->typeId);

	// 同一模板类型多次调用必须返回同一 ID（缓存/惰性分配都不能漂移）
	CHECK(TypeRegistry::TypeIdOf<TransformComponent>() == TypeRegistry::TypeIdOf<TransformComponent>());
}

TEST_CASE("typeid: 未注册类型也能拿到非零 ID，且同一类型始终一致") {
	SHIT_TEST_ENGINE_READY();

	// 用一个绝不会有反射注册的局部类型，模拟「托管组件 / 插件早期挂载」场景：
	// 反射表里没有它，但组件容器仍需要一个非零键，否则所有未注册组件会塌进 0 号槽。
	struct UnregisteredProbe {};
	struct AnotherProbe {};

	const uint32_t a1 = TypeRegistry::TypeIdOf<UnregisteredProbe>();
	const uint32_t a2 = TypeRegistry::TypeIdOf<UnregisteredProbe>();
	const uint32_t b  = TypeRegistry::TypeIdOf<AnotherProbe>();

	CHECK(a1 != 0);
	CHECK(a1 == a2);        // 同一类型稳定
	CHECK(a1 != b);         // 不同类型不冲突
	CHECK(TypeRegistry::GetById(a1) == nullptr);   // 尚未注册 → 反查为空（不是悬垂）
}

TEST_CASE("typeid: qualifiedName 已填充且与裸名解耦") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);

	// 裸名保持向后兼容（.scene 里写的就是裸名）
	CHECK(ti->name == "TransformComponent");
	// 限定名用于身份判定（解决跨命名空间同名）
	CHECK_FALSE(ti->qualifiedName.empty());
	CHECK(ti->qualifiedName.find("TransformComponent") != std::string::npos);
	// 引擎类型应带 Shit:: 前缀
	CHECK(ti->qualifiedName == "Shit::TransformComponent");
}

TEST_CASE("typeid: 按限定名与按裸名查询到同一 TypeInfo") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* byShort = TypeRegistry::Get("TransformComponent");
	const TypeInfo* byQualified = TypeRegistry::Get("Shit::TransformComponent");
	REQUIRE(byShort != nullptr);
	REQUIRE(byQualified != nullptr);
	CHECK(byShort == byQualified);
}

TEST_CASE("typeid: 组件挂载后 getTypeId 与反射表一致") {
	SHIT_TEST_ENGINE_READY();

	auto scene = std::make_unique<Scene>("TypeIdScene");
	scene->init();
	auto* go = scene->createGameObject("G");

	auto* transform = go->addComponent<TransformComponent>();
	REQUIRE(transform != nullptr);

	const TypeInfo* ti = TypeRegistry::Get("TransformComponent");
	REQUIRE(ti != nullptr);
	CHECK(transform->getTypeId() == ti->typeId);

	// 组件容器确实以 typeId 为键
	CHECK(go->getComponents().count(ti->typeId) == 1);
	CHECK(go->getComponents().at(ti->typeId).get() == transform);
}

TEST_CASE("typeid: 不同组件类型占用不同容器槽位") {
	SHIT_TEST_ENGINE_READY();

	auto scene = std::make_unique<Scene>("TypeIdScene2");
	scene->init();
	auto* go = scene->createGameObject("G");

	go->addComponent<TransformComponent>();
	go->addComponent<SpriteRenderer>();

	REQUIRE(go->getComponents().size() == 2);

	const uint32_t tId = TypeRegistry::TypeIdOf<TransformComponent>();
	const uint32_t sId = TypeRegistry::TypeIdOf<SpriteRenderer>();
	CHECK(tId != sId);
	CHECK(go->getComponents().count(tId) == 1);
	CHECK(go->getComponents().count(sId) == 1);

	// 按 ID 移除只影响目标类型
	go->removeComponentById(tId);
	CHECK(go->getComponents().count(tId) == 0);
	CHECK(go->getComponents().count(sId) == 1);
	CHECK(go->getComponent<SpriteRenderer>() != nullptr);
}

TEST_CASE("typeid: 系统表同样按 typeId 索引") {
	SHIT_TEST_ENGINE_READY();

	auto scene = std::make_unique<Scene>("SystemTypeId");
	scene->init();   // 注册默认三系统

	auto* behavior = scene->getSystem<BehaviorSystem>();
	REQUIRE(behavior != nullptr);

	const TypeInfo* ti = TypeRegistry::Get("BehaviorSystem");
	REQUIRE(ti != nullptr);
	CHECK(behavior->getTypeId() == ti->typeId);

	// 按名查询走 typeId 索引，必须命中同一个实例
	CHECK(scene->getSystem("BehaviorSystem") == behavior);
}

TEST_CASE("typeid: 系统 getTypeId 支持按 ID 反查类型名") {
	SHIT_TEST_ENGINE_READY();

	auto scene = std::make_unique<Scene>("SystemTypeId2");
	scene->init();

	System* render = scene->getSystem("RenderSystem");
	REQUIRE(render != nullptr);

	const TypeInfo* ti = TypeRegistry::GetById(render->getTypeId());
	REQUIRE(ti != nullptr);
	CHECK(ti->name == "RenderSystem");
}

TEST_CASE("registry: unregisterType 不影响其他类型的地址与索引（Phase 1.3）") {
	SHIT_TEST_ENGINE_READY();

	// 这是 Phase 1.3 的核心收益：旧实现用 deque 中段 erase，会让其后所有
	// TypeInfo 的地址改变，unregisterType 必须重建全部索引 + 重连 baseType，
	// 而任何下游缓存的 TypeInfo* 都会悬垂。改用 vector<unique_ptr> 后，
	// 删除只销毁被删的那一个，其余元素地址与索引全部不受影响。
	const TypeInfo* before = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(before != nullptr);
	const uint32_t beforeId = before->typeId;
	const std::string beforeName = before->name;

	// 注册一个临时类型再卸载，模拟插件卸载
	ReflectType("TempUnregisterProbe", sizeof(int))
		.Qualified("Test::TempUnregisterProbe")
		.Field("dummy", 0, sizeof(int), "int")
		.Register<int>();

	const TypeInfo* probe = TypeRegistry::Get("Test::TempUnregisterProbe");
	REQUIRE(probe != nullptr);
	const uint32_t probeId = probe->typeId;
	CHECK(probeId != 0);
	CHECK(probeId != beforeId);

	CHECK(TypeRegistry::UnregisterType("Test::TempUnregisterProbe"));
	CHECK(TypeRegistry::Get("Test::TempUnregisterProbe") == nullptr);
	CHECK(TypeRegistry::GetById(probeId) == nullptr);

	// 关键断言：其他类型**指针地址未变**
	const TypeInfo* after = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(after != nullptr);
	CHECK_MESSAGE(after == before,
		"卸载其他类型后 SpriteRenderer 的 TypeInfo 地址发生了变化——"
		"所有缓存过 TypeInfo* 的下游代码都会悬垂");
	CHECK(after->typeId == beforeId);
	CHECK(after->name == beforeName);
}

TEST_CASE("registry: 卸载后重新注册同名类型拿回原 typeId（热重载语义）") {
	SHIT_TEST_ENGINE_READY();

	ReflectType("HotReloadProbe", sizeof(int))
		.Qualified("Test::HotReloadProbe")
		.Field("dummy", 0, sizeof(int), "int")
		.Register<int>();

	const TypeInfo* first = TypeRegistry::Get("Test::HotReloadProbe");
	REQUIRE(first != nullptr);
	const uint32_t firstId = first->typeId;
	REQUIRE(firstId != 0);

	REQUIRE(TypeRegistry::UnregisterType("Test::HotReloadProbe"));
	CHECK(TypeRegistry::Get("Test::HotReloadProbe") == nullptr);

	// 模拟插件重载：同名类型重新注册
	ReflectType("HotReloadProbe", sizeof(int))
		.Qualified("Test::HotReloadProbe")
		.Field("dummy", 0, sizeof(int), "int")
		.Register<int>();

	const TypeInfo* second = TypeRegistry::Get("Test::HotReloadProbe");
	REQUIRE(second != nullptr);
	// 身份必须保持：已加载场景里组件的键（typeId）不能因一次热重载而失效
	CHECK_MESSAGE(second->typeId == firstId,
		"热重载后 typeId 变了（" << firstId << " → " << second->typeId
			<< "）——已加载场景中的组件将失去类型身份");

	TypeRegistry::UnregisterType("Test::HotReloadProbe");
}

TEST_CASE("registry: 重复注册同一类型保持原 typeId（不重新分配）") {
	SHIT_TEST_ENGINE_READY();

	ReflectType("ReRegisterProbe", sizeof(int))
		.Qualified("Test::ReRegisterProbe")
		.Field("dummy", 0, sizeof(int), "int")
		.Register<int>();

	const TypeInfo* first = TypeRegistry::Get("Test::ReRegisterProbe");
	REQUIRE(first != nullptr);
	const uint32_t id = first->typeId;

	// 再注册一次（内容不同：多一个字段），ID 必须沿用
	ReflectType("ReRegisterProbe", sizeof(int))
		.Qualified("Test::ReRegisterProbe")
		.Field("dummy", 0, sizeof(int), "int")
		.Field("dummy2", 0, sizeof(int), "int")
		.Register<int>();

	const TypeInfo* second = TypeRegistry::Get("Test::ReRegisterProbe");
	REQUIRE(second != nullptr);
	CHECK(second->typeId == id);
	// 注册信息应被刷新（新字段生效）
	CHECK(second->fields.size() == 2);
	// 存储地址不变（就地更新而非换对象）
	CHECK(second == first);

	TypeRegistry::UnregisterType("Test::ReRegisterProbe");
}

TEST_CASE("registry: 跨命名空间同名类型可共存（AUDIT.md S5）") {
	SHIT_TEST_ENGINE_READY();

	// 旧实现用裸类型名做键，两个命名空间的 Player 会静默互相覆盖：
	// 引擎 TypeInfo 被插件版替换 → Get(typeid(引擎组件)) 返回 nullptr →
	// .scene 保存丢该组件。改用 qualifiedName 后两者独立存在。
	ReflectType("Player", sizeof(int))
		.Qualified("GameA::Player")
		.Field("hp", 0, sizeof(int), "int")
		.Register<int>();
	ReflectType("Player", sizeof(int))
		.Qualified("GameB::Player")
		.Field("mp", 0, sizeof(int), "int")
		.Register<int>();

	const TypeInfo* a = TypeRegistry::Get("GameA::Player");
	const TypeInfo* b = TypeRegistry::Get("GameB::Player");
	REQUIRE(a != nullptr);
	REQUIRE(b != nullptr);
	CHECK(a != b);
	CHECK(a->typeId != b->typeId);
	CHECK(a->qualifiedName == "GameA::Player");
	CHECK(b->qualifiedName == "GameB::Player");

	// 裸名查询命中先注册的那个（向后兼容策略：保留首个，不覆盖）
	const TypeInfo* shortName = TypeRegistry::Get("Player");
	REQUIRE(shortName != nullptr);
	CHECK(shortName == a);

	TypeRegistry::UnregisterType("GameA::Player");
	TypeRegistry::UnregisterType("GameB::Player");
}

TEST_CASE("registry: 卸载被继承的基类后子类 baseType 断链而非悬垂") {
	SHIT_TEST_ENGINE_READY();

	ReflectType("BaseProbe", sizeof(int))
		.Qualified("Test::BaseProbe")
		.Field("dummy", 0, sizeof(int), "int")
		.Register<int>();
	ReflectType("DerivedProbe", sizeof(int))
		.Qualified("Test::DerivedProbe")
		.Base("Test::BaseProbe")
		.Field("dummy", 0, sizeof(int), "int")
		.Register<int>();

	const TypeInfo* derived = TypeRegistry::Get("Test::DerivedProbe");
	REQUIRE(derived != nullptr);
	REQUIRE(derived->baseType != nullptr);
	CHECK(derived->baseType->qualifiedName == "Test::BaseProbe");

	// 卸载基类：子类的 baseType 必须置空（不能指向已释放对象）
	REQUIRE(TypeRegistry::UnregisterType("Test::BaseProbe"));
	CHECK(derived->baseType == nullptr);

	TypeRegistry::UnregisterType("Test::DerivedProbe");
}
