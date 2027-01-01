// ============================================================================
// 「每类型一组件」—— 已拍板的设计约束（2026-12-26，见 ARCHITECTURE_ROADMAP.md §5 D6）
//
// 约束：同一个 GameObject 上，每种组件类型**至多一个实例**（容器键 = 稳定
// typeId）。原生组件与托管脚本一视同仁：一个脚本类也是一种组件类型，同一
// 对象不能挂两份同类脚本（要两份就建两个对象，或拆成两个脚本类）。
//
// 这是刻意选定的约束，不是待修的实现缺口。这组用例把它从"容器形状的副作用"
// 变成被测试钉住的可观测契约——以后谁想改成多实例，必须显式改这里并重读
// 决策记录，而不是顺手把去重逻辑删掉。
//
// 覆盖的入口（每个入口的"重复"语义必须一致：不新建、不替换、不重跑生命周期）：
//   1. addComponent<T>()         —— 第二次调用不构造实例，返回已有
//   2. addComponentInstance()    —— 重复实例被销毁（不进 onCreate/onAttach），返回已有
//   3. 托管脚本（ManagedComponent）—— 不同脚本类型各占一个槽位；同类脚本第二份被丢弃
//   4. .scene / .prefab 反序列化  —— 同类型重复条目合并到已有实例，后者字段覆盖前者
//   5. 移除后可重新添加           —— "至多一个"而不是"一生一个"
//
// C ABI 入口（GameObject_AddComponent 幂等）由 capi_smoke.c 钉住；
// C# 侧（GameObject.AddComponent<T> 返回同一句柄）由 ScriptDispatcherTests 钉住。
// 全部用例不依赖 .NET / SDL 窗口，可在 headless CI 四平台跑。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>
#include <ShitEngine/Scripting/ManagedComponent.h>

#include <string>

using namespace Shit;
using json = nlohmann::json;

namespace {

	std::unique_ptr<Scene> makeScene(const char* name = "UniquenessScene") {
		auto scene = std::make_unique<Scene>(name);
		scene->init();   // 默认系统齐备：挂载路径与真实场景一致（含 BehaviorSystem）
		return scene;
	}

	/// 未进反射表的探针组件：typeId 走"惰性分配"退路（ComponentTypeIdOf）。
	/// 用静态计数器观测生命周期——"重复实例被丢弃"必须表现为**没有**再触发
	/// onCreate/onAttach，且析构一次（不留泄漏）。
	struct ProbeComponent : Component {
		static inline int constructed = 0;
		static inline int destroyed = 0;
		static inline int created = 0;
		static inline int attached = 0;

		int value = 0;

		static void reset() { constructed = destroyed = created = attached = 0; }

		ProbeComponent() { ++constructed; }
		~ProbeComponent() override { ++destroyed; }
		void onCreate() override { ++created; }
		void onAttach() override {
			Component::onAttach();   // 基类默认实现才是注册入口
			++attached;
		}
	};

	/// 另一个探针类型（不同 typeId）——证明"不同类型各占一个槽位、互不挤占"。
	struct OtherProbeComponent : Component {
		static inline int constructed = 0;
		static inline int destroyed = 0;
		static inline int created = 0;
		static inline int attached = 0;

		static void reset() { constructed = destroyed = created = attached = 0; }

		OtherProbeComponent() { ++constructed; }
		~OtherProbeComponent() override { ++destroyed; }
		void onCreate() override { ++created; }
		void onAttach() override {
			Component::onAttach();
			++attached;
		}
	};

	/// 注册一个假的「托管脚本类型」（无 RTTI 身份、无反射字段），返回其 typeId。
	/// 与 test_managed_identity.cpp 的 registerFakeScriptType 同形；这里需要的是
	/// 能用 `ManagedComponent(typeId)` 真实挂到 GameObject 上的 typeId。
	uint32_t registerFakeScriptType(const char* name) {
		const std::string unique = std::string("UniquenessScript_") + name;

		TypeInfo info;
		info.name = unique;
		info.qualifiedName = std::string("TestGame.") + name;
		info.size = sizeof(ManagedComponent);
		TypeRegistry::Register(std::move(info));

		const TypeInfo* ti = TypeRegistry::Get(unique);
		REQUIRE(ti != nullptr);
		REQUIRE(ti->typeId != 0);
		return ti->typeId;
	}

	/// 在 GameObject 的组件表里数"某一类型"的实例数。
	int countByTypeId(GameObject* go, uint32_t typeId) {
		int n = 0;
		for (const auto& [id, comp] : go->getComponents()) {
			if (id == typeId && comp) ++n;
		}
		return n;
	}

} // namespace

// ============================================================================
// 1. addComponent<T>()：第二次调用不构造、不覆盖、不重跑生命周期
// ============================================================================

TEST_CASE("唯一性: addComponent<T> 第二次调用不构造第二个实例，返回已有且状态不变") {
	SHIT_TEST_ENGINE_READY();
	ProbeComponent::reset();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");
	REQUIRE(go != nullptr);

	auto* first = go->addComponent<ProbeComponent>();
	REQUIRE(first != nullptr);
	CHECK(ProbeComponent::constructed == 1);
	CHECK(ProbeComponent::created == 1);
	CHECK(ProbeComponent::attached == 1);
	CHECK(ProbeComponent::destroyed == 0);
	CHECK(go->getComponents().size() == 1);
	CHECK(go->hasComponent<ProbeComponent>());
	CHECK(go->getComponent<ProbeComponent>() == first);

	first->value = 42;
	const uint64_t uuid = first->getUuid();
	const uint64_t generationBefore = scene->getGeneration();

	// 第二次：必须直接返回已有实例——不构造、不调 onCreate/onAttach、不动字段与 UUID
	auto* second = go->addComponent<ProbeComponent>();
	CHECK(second == first);
	CHECK(ProbeComponent::constructed == 1);
	CHECK(ProbeComponent::created == 1);
	CHECK(ProbeComponent::attached == 1);
	CHECK(ProbeComponent::destroyed == 0);
	CHECK(go->getComponents().size() == 1);
	CHECK(countByTypeId(go, ComponentTypeIdOf(first)) == 1);
	CHECK(first->value == 42);
	CHECK(first->getUuid() == uuid);
	// 结构未变：也不应无谓地递增场景代数（编辑器据此重建场景树）
	CHECK(scene->getGeneration() == generationBefore);
}

TEST_CASE("唯一性: 不同组件类型各占一个槽位，互不挤占") {
	SHIT_TEST_ENGINE_READY();
	ProbeComponent::reset();
	OtherProbeComponent::reset();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");

	auto* a = go->addComponent<ProbeComponent>();
	auto* b = go->addComponent<OtherProbeComponent>();
	REQUIRE(a != nullptr);
	REQUIRE(b != nullptr);

	CHECK(ComponentTypeIdOf(a) != ComponentTypeIdOf(b));
	CHECK(go->getComponents().size() == 2);
	CHECK(go->getComponent<ProbeComponent>() == a);
	CHECK(go->getComponent<OtherProbeComponent>() == b);

	// 再各加一次：仍各只有一份，且仍是原来那两个指针
	CHECK(go->addComponent<ProbeComponent>() == a);
	CHECK(go->addComponent<OtherProbeComponent>() == b);
	CHECK(go->getComponents().size() == 2);
	CHECK(ProbeComponent::constructed == 1);
	CHECK(OtherProbeComponent::constructed == 1);
	CHECK(ProbeComponent::attached == 1);
	CHECK(OtherProbeComponent::attached == 1);

	// 移除其中一个类型不影响另一个
	go->removeComponent<ProbeComponent>();
	CHECK(go->getComponents().size() == 1);
	CHECK(go->getComponent<ProbeComponent>() == nullptr);
	CHECK(go->getComponent<OtherProbeComponent>() == b);
	CHECK(ProbeComponent::destroyed == 1);
	CHECK(OtherProbeComponent::destroyed == 0);
}

// ============================================================================
// 2. addComponentInstance()：重复实例被丢弃并销毁，已有实例毫发无损
// ============================================================================

TEST_CASE("唯一性: addComponentInstance 丢弃重复实例（不触发其生命周期、不泄漏）") {
	SHIT_TEST_ENGINE_READY();
	ProbeComponent::reset();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");

	auto* first = new ProbeComponent();
	REQUIRE(go->addComponentInstance(first) == first);
	CHECK(ProbeComponent::constructed == 1);
	CHECK(ProbeComponent::created == 1);
	CHECK(ProbeComponent::attached == 1);
	CHECK(ProbeComponent::destroyed == 0);
	first->value = 7;
	const uint64_t uuid = first->getUuid();

	// 第二个同类型实例：created 在挂载前已构造（constructed=2），但不得进入
	// onCreate/onAttach，且必须被销毁（destroyed=1）——否则是泄漏。
	auto* duplicate = new ProbeComponent();
	duplicate->value = 999;
	CHECK(ProbeComponent::constructed == 2);

	Component* returned = go->addComponentInstance(duplicate);
	CHECK(returned == first);                          // 返回已有实例，不是 duplicate
	CHECK(ProbeComponent::constructed == 2);
	CHECK(ProbeComponent::created == 1);               // duplicate 的 onCreate 没跑
	CHECK(ProbeComponent::attached == 1);              // duplicate 的 onAttach 没跑
	CHECK(ProbeComponent::destroyed == 1);             // duplicate 已被 delete

	CHECK(go->getComponents().size() == 1);
	CHECK(go->getComponent<ProbeComponent>() == first);
	CHECK(first->getOwner() == go);
	CHECK(first->getUuid() == uuid);                   // 已有实例的身份不变
	CHECK(first->value == 7);                          // 已有实例的字段不被 duplicate 覆盖
	CHECK(first->getTypeId() == ComponentTypeIdOf(first));
}

TEST_CASE("唯一性: 通过反射工厂（字符串类型名）重复添加也落到已有实例") {
	SHIT_TEST_ENGINE_READY();

	// 反射路径（TypeInfo::Create 或者 editor 的 addComponentToObject）同样受约束。
	auto scene = makeScene();
	auto* go = scene->createGameObject("G");

	const TypeInfo* ti = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(ti != nullptr);
	REQUIRE(ti->factory != nullptr);

	auto* first = static_cast<Component*>(ti->Create());
	REQUIRE(first != nullptr);
	CHECK(go->addComponentInstance(first) == first);

	auto* duplicate = static_cast<Component*>(ti->Create());
	REQUIRE(duplicate != nullptr);
	REQUIRE(duplicate != first);

	Component* returned = go->addComponentInstance(duplicate);
	CHECK(returned == first);
	CHECK(go->getComponents().size() == 1);
	CHECK(go->getComponents().at(ti->typeId).get() == first);
	CHECK(go->getComponent<SpriteRenderer>() == first);
}

// ============================================================================
// 3. 托管脚本：不同脚本类型可共存，同一脚本类第二份被丢弃
// ============================================================================

TEST_CASE("唯一性: 同一对象可挂多个不同脚本类型，但同一脚本类只能挂一份") {
	SHIT_TEST_ENGINE_READY();

	// 无 .NET 时 `ensureScriptInstance` 必然失败（脚本宿主未加载），但挂载/去重
	// 走的是纯 C++ 容器路径——正是要测的东西。错误日志会出现一两次，属预期。
	const uint32_t typeA = registerFakeScriptType("DupA");
	const uint32_t typeB = registerFakeScriptType("DupB");
	REQUIRE(typeA != typeB);
	const std::string nameA = TypeRegistry::GetById(typeA)->name;
	const std::string nameB = TypeRegistry::GetById(typeB)->name;

	auto scene = makeScene();
	auto* go = scene->createGameObject("Hero");

	// 第一份 A：进入容器并触发挂载
	auto* a1 = new ManagedComponent(typeA);
	REQUIRE(go->addComponentInstance(a1) == a1);
	CHECK(go->getComponents().size() == 1);
	CHECK(go->getComponents().at(typeA).get() == a1);
	CHECK(a1->getScriptTypeId() == typeA);
	CHECK(a1->getScriptTypeName() == nameA);

	// 第二份 A：同类型 → 丢弃，返回第一份；容器里仍只有一个 A
	auto* a2 = new ManagedComponent(typeA);
	CHECK(go->addComponentInstance(a2) == a1);
	CHECK(go->getComponents().size() == 1);
	CHECK(countByTypeId(go, typeA) == 1);
	CHECK(go->getComponents().at(typeA).get() == a1);
	CHECK(a1->getScriptTypeName() == nameA);

	// 不同类型的 B：另占一个槽位，与 A 共存（"同一对象挂两个不同脚本"仍成立）
	auto* b1 = new ManagedComponent(typeB);
	CHECK(go->addComponentInstance(b1) == b1);
	CHECK(b1 != a1);
	CHECK(go->getComponents().size() == 2);
	CHECK(go->getComponents().at(typeA).get() == a1);
	CHECK(go->getComponents().at(typeB).get() == b1);
	CHECK(b1->getScriptTypeName() == nameB);
	CHECK(b1->getScriptTypeId() == typeB);
	CHECK(a1->getScriptTypeName() == nameA);

	// B 的第二份同样被丢弃
	auto* b2 = new ManagedComponent(typeB);
	CHECK(go->addComponentInstance(b2) == b1);
	CHECK(go->getComponents().size() == 2);
	CHECK(go->getComponents().at(typeB).get() == b1);

	// 按类型移除 A 只移 A；之后可以重新挂一份新的 A（"至多一个"，不是"永久占用"）
	go->removeComponentById(typeA);
	CHECK(go->getComponents().size() == 1);
	CHECK(go->getComponents().count(typeA) == 0);
	CHECK(go->getComponents().at(typeB).get() == b1);

	auto* a3 = new ManagedComponent(typeA);
	CHECK(go->addComponentInstance(a3) == a3);
	CHECK(go->getComponents().size() == 2);
	CHECK(go->getComponents().at(typeA).get() == a3);
	CHECK(go->getComponents().at(typeB).get() == b1);
}

TEST_CASE("唯一性: 移除后可以重新添加同类型（至多一个，不是只能用一次）") {
	SHIT_TEST_ENGINE_READY();
	ProbeComponent::reset();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");

	auto* first = go->addComponent<ProbeComponent>();
	REQUIRE(first != nullptr);
	first->value = 1;
	const auto firstUuid = first->getUuid();

	go->removeComponent<ProbeComponent>();
	CHECK(ProbeComponent::destroyed == 1);
	CHECK(go->getComponents().empty());
	CHECK(go->getComponent<ProbeComponent>() == nullptr);

	auto* second = go->addComponent<ProbeComponent>();
	REQUIRE(second != nullptr);
	// 不能比较裸指针：移除后分配器可能复用同一地址（Linux/macOS 实测会），
	// 身份是否新建由 UUID 判断。
	CHECK(second->getUuid() != firstUuid);
	CHECK(go->getComponents().size() == 1);
	CHECK(ProbeComponent::constructed == 2);
	CHECK(ProbeComponent::created == 2);
	CHECK(ProbeComponent::attached == 2);
	CHECK(second->value == 0);   // 新实例是新状态，不是复活的旧实例
}

// ============================================================================
// 4. 反序列化：重复条目合并到已有实例（后者字段覆盖前者），不产生第二个实例
// ============================================================================

TEST_CASE("唯一性: .scene 里同对象重复组件条目合并为一个实例，后条目字段生效") {
	SHIT_TEST_ENGINE_READY();

	// 手写一份 v2 场景：同一个对象上列了两次 TransformComponent。
	// （旧版本编辑器/手改/坏合并脚本都可能写出这种文件。）
	json doc = {
		{ "version", SceneSerializer::kVersion },
		{ "objects", json::array({
			json{
				{ "name", "DupComp" },
				{ "parent", -1 },
				{ "data", json::array({
					json{ { "type", "TransformComponent" },
					       { "fields", json{ { "m_position", json::array({ 1.0, 2.0 }) } } } },
					json{ { "type", "TransformComponent" },
					       { "fields", json{ { "m_position", json::array({ 5.0, 6.0 }) } } } },
				}) },
			},
		}) },
	};

	auto scene = makeScene();
	SceneSerializer::fromJson(doc, scene.get());

	GameObject* go = scene->findGameObjectByName("DupComp");
	REQUIRE(go != nullptr);

	const uint32_t transformId = TypeRegistry::TypeIdOf<TransformComponent>();
	CHECK(countByTypeId(go, transformId) == 1);   // 一个类型只有一个槽位可放
	CHECK(go->getComponents().size() == 1);       // 目录里也只列了一份

	auto* t = go->getComponent<TransformComponent>();
	REQUIRE(t != nullptr);
	CHECK(t->getPosition().x == doctest::Approx(5.0f));   // 后一条目覆盖前一条目
	CHECK(t->getPosition().y == doctest::Approx(6.0f));

	// 再存一次：只剩一个条目（自愈，不会把重复继续传播下去）
	const json saved = SceneSerializer::toJson(scene.get());
	int transformEntries = 0;
	for (const auto& entry : saved["objects"]) {
		if (entry.value("name", std::string()) != "DupComp") continue;
		for (const auto& comp : entry["data"]) {
			if (comp.value("type", std::string()) == "TransformComponent") ++transformEntries;
		}
	}
	CHECK(transformEntries == 1);
}

TEST_CASE("唯一性: 预制体重复条目 apply 到已有同类型组件的对象上仍只有一份") {
	SHIT_TEST_ENGINE_READY();

	// 预制体自身带两条同类型条目（坏数据），并且目标对象已经持有一个同类组件：
	// 三条写入都必须落到同一个实例上，只保留一份。
	json prefabJson = json::array({
		json{ { "type", "TransformComponent" },
		      { "fields", json{ { "m_position", json::array({ 10.0, 20.0 }) } } } },
		json{ { "type", "TransformComponent" },
		      { "fields", json{ { "m_position", json::array({ 30.0, 40.0 }) } } } },
	});
	Prefab prefab = Prefab::FromJson(prefabJson);

	auto scene = makeScene();
	auto* go = scene->createGameObject("Existing");
	auto* existing = go->addComponent<TransformComponent>();
	REQUIRE(existing != nullptr);
	existing->setPosition({ 100.0f, 200.0f });
	const uint64_t uuid = existing->getUuid();

	prefab.apply(go);

	const uint32_t transformId = TypeRegistry::TypeIdOf<TransformComponent>();
	CHECK(countByTypeId(go, transformId) == 1);
	CHECK(go->getComponents().size() == 1);
	CHECK(go->getComponent<TransformComponent>() == existing);   // 复用已有实例
	CHECK(existing->getUuid() == uuid);                           // 身份不被替换
	CHECK(existing->getPosition().x == doctest::Approx(30.0f));   // 最后一条字段生效
	CHECK(existing->getPosition().y == doctest::Approx(40.0f));
}

// C# 侧的 API 面由 Scripting/tests 的 ExportScannerTests 钉住：
// ScriptComponentAttribute 不得再有 AllowMultiple 开关（从未被引擎实现）。
