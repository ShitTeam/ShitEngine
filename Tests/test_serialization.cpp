// ============================================================================
// 序列化往返（.scene / .prefab / 版本校验）
//
// 这是「用户数据不丢」的最后一道防线。AUDIT.md 里多数 Critical 都出在这条链路上
// （Tilemap 瓦片每次保存全丢、AnimFrame 双真值、损坏 prefab 异常穿透）。
// 这些用例用真实引擎类型跑完整往返，而不是构造假数据。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

using namespace Shit;
using json = nlohmann::json;

namespace {

	/// 建一个「编辑器态」场景（非运行态：对象立即入容器，便于断言）
	std::unique_ptr<Scene> makeScene(const char* name = "TestScene") {
		auto scene = std::make_unique<Scene>(name);
		scene->init();   // 注册默认系统（Behavior / Physics / Render / UI）
		return scene;
	}

	json roundTrip(Scene* scene) {
		json saved = SceneSerializer::toJson(scene);
		auto fresh = makeScene("Reloaded");
		SceneSerializer::fromJson(saved, fresh.get());
		return SceneSerializer::toJson(fresh.get());
	}

} // namespace

// ── 版本校验 ────────────────────────────────────────────────────────────

TEST_CASE("serialize: 无 version 字段视为 v1 可读") {
	SHIT_TEST_ENGINE_READY();

	json legacy = { { "objects", json::array() } };
	CHECK(SceneSerializer::checkVersion(legacy));
}

TEST_CASE("serialize: 当前版本可读") {
	SHIT_TEST_ENGINE_READY();

	json doc = { { "version", SceneSerializer::kVersion }, { "objects", json::array() } };
	std::string err;
	CHECK(SceneSerializer::checkVersion(doc, &err));
	CHECK(err.empty());
}

TEST_CASE("serialize: 高版本明确拒绝并给出原因") {
	SHIT_TEST_ENGINE_READY();

	// 旧引擎读新文件时静默部分解析 → 保存后丢用户数据。必须拒绝。
	json doc = { { "version", SceneSerializer::kVersion + 1 }, { "objects", json::array() } };
	std::string err;
	CHECK_FALSE(SceneSerializer::checkVersion(doc, &err));
	CHECK_FALSE(err.empty());
	// 报错里应包含版本号，便于用户判断
	CHECK(err.find(std::to_string(SceneSerializer::kVersion + 1)) != std::string::npos);
}

TEST_CASE("serialize: version 非整数被拒绝") {
	SHIT_TEST_ENGINE_READY();

	for (const json& bad : { json("2"), json(2.5), json(true), json::array({ 2 }) }) {
		json doc = { { "version", bad }, { "objects", json::array() } };
		CHECK_FALSE(SceneSerializer::checkVersion(doc));
	}
}

TEST_CASE("serialize: 顶层不是对象被拒绝") {
	SHIT_TEST_ENGINE_READY();

	CHECK_FALSE(SceneSerializer::checkVersion(json::array()));
	CHECK_FALSE(SceneSerializer::checkVersion(json("nope")));
}

TEST_CASE("serialize: fromJson 遇不兼容版本时不触碰场景") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* keep = scene->createGameObject("KeepMe");
	keep->addComponent<TransformComponent>();
	const size_t before = scene->getGameObjects().size();

	json bad = { { "version", SceneSerializer::kVersion + 5 },
	             { "objects", json::array({ { { "name", "ShouldNotAppear" }, { "data", json::array() } } }) } };
	SceneSerializer::fromJson(bad, scene.get());

	// 场景必须原样：既不能清空，也不能载入
	CHECK(scene->getGameObjects().size() == before);
	CHECK(scene->findGameObjectByName("KeepMe") != nullptr);
	CHECK(scene->findGameObjectByName("ShouldNotAppear") == nullptr);
}

// ── 基础往返 ────────────────────────────────────────────────────────────

TEST_CASE("serialize: 空场景往返稳定") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	json a = SceneSerializer::toJson(scene.get());
	CHECK(a.contains("objects"));
	CHECK(a["version"] == SceneSerializer::kVersion);

	// 空场景 fromJson 会补默认相机（渲染兜底），往返两次后应稳定
	auto again = makeScene("Again");
	SceneSerializer::fromJson(a, again.get());
	json b = SceneSerializer::toJson(again.get());
	json c = SceneSerializer::toJson(again.get());
	CHECK(b == c);   // 幂等
}

TEST_CASE("serialize: 对象名 / tag / active 往返") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Player");
	go->setTag("player");
	go->setActive(false);
	go->addComponent<TransformComponent>();

	json saved = SceneSerializer::toJson(scene.get());

	// 检查落盘形态：空 tag / 启用态不写入（保持旧文件兼容）
	REQUIRE(saved["objects"].is_array());
	REQUIRE(saved["objects"].size() == 1);
	const json& entry = saved["objects"][0];
	CHECK(entry["name"] == "Player");
	CHECK(entry["tag"] == "player");
	CHECK(entry["active"] == false);
	CHECK(entry["parent"] == -1);

	auto fresh = makeScene("Reloaded");
	SceneSerializer::fromJson(saved, fresh.get());
	GameObject* reloaded = fresh->findGameObjectByName("Player");
	REQUIRE(reloaded != nullptr);
	CHECK(reloaded->getTag() == "player");
	CHECK_FALSE(reloaded->isActive());
}

TEST_CASE("serialize: 空 tag / 启用态不写入（旧文件兼容）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Plain");
	go->addComponent<TransformComponent>();

	json saved = SceneSerializer::toJson(scene.get());
	const json& entry = saved["objects"][0];
	CHECK_FALSE(entry.contains("tag"));
	CHECK_FALSE(entry.contains("active"));
}

TEST_CASE("serialize: 父子层级往返（parent 按下标还原）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* root = scene->createGameObject("Root");
	root->addComponent<TransformComponent>();
	auto* child = scene->createGameObject("Child");
	child->addComponent<TransformComponent>();
	child->setParent(root);
	auto* grandchild = scene->createGameObject("Grandchild");
	grandchild->addComponent<TransformComponent>();
	grandchild->setParent(child);

	json saved = SceneSerializer::toJson(scene.get());

	// 父必须先于子出现（加载时按下标引用父）
	CHECK(saved["objects"][0]["name"] == "Root");
	CHECK(saved["objects"][0]["parent"] == -1);
	CHECK(saved["objects"][1]["name"] == "Child");
	CHECK(saved["objects"][1]["parent"] == 0);
	CHECK(saved["objects"][2]["name"] == "Grandchild");
	CHECK(saved["objects"][2]["parent"] == 1);

	auto fresh = makeScene("Reloaded");
	SceneSerializer::fromJson(saved, fresh.get());
	GameObject* r = fresh->findGameObjectByName("Root");
	GameObject* c = fresh->findGameObjectByName("Child");
	GameObject* g = fresh->findGameObjectByName("Grandchild");
	REQUIRE(r != nullptr);
	REQUIRE(c != nullptr);
	REQUIRE(g != nullptr);
	CHECK(c->getParent() == r);
	CHECK(g->getParent() == c);
}

TEST_CASE("serialize: Transform 字段值精确往返") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Obj");
	auto* t = go->addComponent<TransformComponent>();
	t->setPosition(Vector2{ 123.5f, -45.25f });
	t->setScale(Vector2{ 2.0f, 3.0f });
	t->setRotation(37.5f);

	json saved = SceneSerializer::toJson(scene.get());
	auto fresh = makeScene("Reloaded");
	SceneSerializer::fromJson(saved, fresh.get());

	GameObject* reloaded = fresh->findGameObjectByName("Obj");
	REQUIRE(reloaded != nullptr);
	auto* rt = reloaded->getComponent<TransformComponent>();
	REQUIRE(rt != nullptr);
	CHECK(rt->getPosition().x == doctest::Approx(123.5f));
	CHECK(rt->getPosition().y == doctest::Approx(-45.25f));
	CHECK(rt->getScale().x == doctest::Approx(2.0f));
	CHECK(rt->getScale().y == doctest::Approx(3.0f));
	CHECK(rt->getRotation() == doctest::Approx(37.5f));
}

TEST_CASE("serialize: SpriteRenderer 纹理路径往返（不影响运行时状态）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Sprite");
	go->addComponent<TransformComponent>();
	auto* sr = go->addComponent<SpriteRenderer>();
	REQUIRE(sr != nullptr);

	// 只写路径字段，不真正加载纹理（headless 下无渲染器）
	const TypeInfo* ti = TypeRegistry::Get("SpriteRenderer");
	REQUIRE(ti != nullptr);
	for (const auto& f : ti->fields) {
		if (f.name == "m_texturePath") {
			*static_cast<std::string*>(f.GetFieldPtr(sr)) = "Assets/hero.png";
			break;
		}
	}

	json saved = SceneSerializer::toJson(scene.get());
	auto fresh = makeScene("Reloaded");
	SceneSerializer::fromJson(saved, fresh.get());

	GameObject* reloaded = fresh->findGameObjectByName("Sprite");
	REQUIRE(reloaded != nullptr);
	auto* rsr = reloaded->getComponent<SpriteRenderer>();
	REQUIRE(rsr != nullptr);

	bool found = false;
	for (const auto& f : ti->fields) {
		if (f.name != "m_texturePath") continue;
		CHECK(*static_cast<std::string*>(f.GetFieldPtr(rsr)) == "Assets/hero.png");
		found = true;
		break;
	}
	CHECK(found);
}

TEST_CASE("serialize: 组件 UUID 随场景落盘并可被引用寻址") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Owner");
	go->addComponent<TransformComponent>();
	auto* t = go->getComponent<TransformComponent>();
	REQUIRE(t != nullptr);
	const uint64_t uuid = t->getUuid();
	CHECK(uuid != 0);

	// 载入后 UUID 索引应能找到同一个组件
	CHECK(scene->componentByUuid(uuid) == t);

	json saved = SceneSerializer::toJson(scene.get());
	auto fresh = makeScene("Reloaded");
	SceneSerializer::fromJson(saved, fresh.get());

	Component* resolved = fresh->componentByUuid(uuid);
	REQUIRE(resolved != nullptr);
	CHECK(resolved->getUuid() == uuid);
}

TEST_CASE("serialize: 未注册组件类型被跳过而不崩溃") {
	SHIT_TEST_ENGINE_READY();

	// 模拟「场景里有本机没装的插件组件」：反序列化应跳过该组件，
	// 其余组件与对象照常载入（而不是整体失败）
	json doc = {
		{ "version", SceneSerializer::kVersion },
		{ "objects", json::array({
			json{
				{ "name", "Mixed" },
				{ "parent", -1 },
				{ "data", json::array({
					json{ { "type", "NoSuchComponentXYZ" }, { "fields", json::object() } },
					json{ { "type", "TransformComponent" }, { "fields", json::object({ { "m_rotation", 12.0f } }) } },
				}) },
			},
		}) },
	};

	auto scene = makeScene();
	SceneSerializer::fromJson(doc, scene.get());

	GameObject* go = scene->findGameObjectByName("Mixed");
	REQUIRE(go != nullptr);
	auto* t = go->getComponent<TransformComponent>();
	REQUIRE(t != nullptr);
	CHECK(t->getRotation() == doctest::Approx(12.0f));
}

TEST_CASE("serialize: 非法对象条目被跳过但后续下标不错位") {
	SHIT_TEST_ENGINE_READY();

	// 非法条目必须占位（nullptr），否则后续对象的 parent 下标整体前移一格
	json doc = {
		{ "version", SceneSerializer::kVersion },
		{ "objects", json::array({
			json("this is not an object"),                 // 下标 0：非法
			json{ { "name", "Parent" }, { "parent", -1 }, { "data", json::array() } },  // 下标 1
			json{ { "name", "Child" }, { "parent", 1 }, { "data", json::array() } },    // 下标 2
		}) },
	};

	auto scene = makeScene();
	SceneSerializer::fromJson(doc, scene.get());

	GameObject* parent = scene->findGameObjectByName("Parent");
	GameObject* child = scene->findGameObjectByName("Child");
	REQUIRE(parent != nullptr);
	REQUIRE(child != nullptr);
	CHECK(child->getParent() == parent);
}

TEST_CASE("serialize: 重复往返不漂移（save→load→save 完全相等）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* root = scene->createGameObject("Root");
	auto* t = root->addComponent<TransformComponent>();
	t->setPosition(Vector2{ 7.0f, 8.0f });
	auto* child = scene->createGameObject("Child");
	child->addComponent<TransformComponent>();
	child->setParent(root);

	// 必须先放一个启用相机：否则首次 fromJson 会触发"无相机 → 补 game_camera"
	// 的兜底，那是**预期行为**而非漂移，会让本用例误判。
	auto* cam = scene->createGameObject("game_camera");
	cam->addComponent<TransformComponent>();
	cam->addComponent<CameraComponent>();

	json first = SceneSerializer::toJson(scene.get());

	// 连续三次往返，每次结果必须逐字节相等
	json current = first;
	for (int i = 0; i < 3; ++i) {
		auto s = makeScene("RT");
		SceneSerializer::fromJson(current, s.get());
		current = SceneSerializer::toJson(s.get());
		CHECK_MESSAGE(current == first, "第 " << (i + 1) << " 次往返发生漂移");
	}
}

TEST_CASE("serialize: 空场景载入会补默认相机（兜底行为）") {
	SHIT_TEST_ENGINE_READY();

	// 上一条用例刻意规避了相机兜底，这里正面锁住该行为：
	// 无相机的场景载入后必须出现 enabled 的 game_camera，否则运行起来是黑屏。
	auto scene = makeScene();
	scene->createGameObject("NoCameraHere")->addComponent<TransformComponent>();

	json saved = SceneSerializer::toJson(scene.get());
	auto fresh = makeScene("Loaded");
	SceneSerializer::fromJson(saved, fresh.get());

	CHECK(fresh->hasEnabledCamera());
	GameObject* cam = fresh->findGameObjectByName("game_camera");
	REQUIRE(cam != nullptr);
	auto* camComp = cam->getComponent<CameraComponent>();
	REQUIRE(camComp != nullptr);
	CHECK(camComp->isEnabled());
}

TEST_CASE("serialize: 单对象子树 toJson 生成合法 .prefab（根 parent=-1）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* root = scene->createGameObject("PrefabRoot");
	root->addComponent<TransformComponent>();
	auto* child = scene->createGameObject("PrefabChild");
	child->addComponent<TransformComponent>();
	child->setParent(root);

	json prefab = SceneSerializer::toJson(root);
	REQUIRE(prefab["objects"].is_array());
	REQUIRE(prefab["objects"].size() == 2);
	CHECK(prefab["objects"][0]["name"] == "PrefabRoot");
	CHECK(prefab["objects"][0]["parent"] == -1);
	CHECK(prefab["objects"][1]["parent"] == 0);

	// 应能作为场景片段直接实例化
	auto fresh = makeScene("Inst");
	SceneSerializer::fromJson(prefab, fresh.get());
	CHECK(fresh->findGameObjectByName("PrefabRoot") != nullptr);
	CHECK(fresh->findGameObjectByName("PrefabChild") != nullptr);
}

TEST_CASE("serialize: Prefab 捕获与实例化保持字段值") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Src");
	auto* t = go->addComponent<TransformComponent>();
	t->setPosition(Vector2{ 3.0f, 9.0f });
	go->setTag("enemy");

	Prefab prefab = Prefab::Capture(go);
	CHECK(prefab.hasData());

	json j = prefab.toJson();
	Prefab restored = Prefab::FromJson(j);

	GameObject* inst = restored.instantiate(scene.get(), "Instance");
	REQUIRE(inst != nullptr);
	CHECK(inst->getName() == "Instance");
	auto* it = inst->getComponent<TransformComponent>();
	REQUIRE(it != nullptr);
	CHECK(it->getPosition().x == doctest::Approx(3.0f));
	CHECK(it->getPosition().y == doctest::Approx(9.0f));
}

TEST_CASE("serialize: 运行时实例化不复用 UUID（防跨实例引用串线）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Src");
	go->addComponent<TransformComponent>();
	Prefab prefab = Prefab::Capture(go);

	GameObject* a = prefab.instantiate(scene.get(), "A");
	GameObject* b = prefab.instantiate(scene.get(), "B");
	REQUIRE(a != nullptr);
	REQUIRE(b != nullptr);

	auto* ta = a->getComponent<TransformComponent>();
	auto* tb = b->getComponent<TransformComponent>();
	REQUIRE(ta != nullptr);
	REQUIRE(tb != nullptr);
	CHECK(ta->getUuid() != tb->getUuid());
	CHECK(ta->getUuid() != 0);
	CHECK(tb->getUuid() != 0);
}

// ── 系统列表落盘（默认系统里带反射字段的必须往返）────────────────────────

TEST_CASE("serialize: PhysicsSystem2D 成为默认系统后其字段仍随场景往返") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* physics = scene->getSystem<PhysicsSystem2D>();
	REQUIRE(physics != nullptr);
	physics->setGravity(Vector2{ 12.0f, 34.0f });   // 非默认值

	json saved = SceneSerializer::toJson(scene.get());
	REQUIRE(saved.contains("systems"));
	const json* entry = nullptr;
	for (const auto& s : saved["systems"]) {
		if (s.value("type", std::string()) == "PhysicsSystem2D") { entry = &s; break; }
	}
	REQUIRE(entry != nullptr);
	REQUIRE(entry->contains("fields"));
	CHECK((*entry)["fields"]["m_gravity"][0].get<float>() == doctest::Approx(12.0f));
	CHECK((*entry)["fields"]["m_gravity"][1].get<float>() == doctest::Approx(34.0f));

	// 没有反射字段的默认系统不写进 systems（保持旧文件紧凑）
	for (const auto& s : saved["systems"]) {
		const std::string name = s.value("type", std::string());
		CHECK(name != "BehaviorSystem");
		CHECK(name != "RenderSystem");
		CHECK(name != "UIRenderSystem");
	}

	// 载入到另一个场景：字段必须覆盖默认值（不能因为名字在默认集合里就被跳过）
	auto fresh = makeScene("Fresh");
	auto* freshPhysics = fresh->getSystem<PhysicsSystem2D>();
	REQUIRE(freshPhysics != nullptr);
	CHECK(freshPhysics->getGravity().y == doctest::Approx(320.0f));   // 载入前是默认值
	SceneSerializer::fromJson(saved, fresh.get());
	CHECK(freshPhysics->getGravity().x == doctest::Approx(12.0f));
	CHECK(freshPhysics->getGravity().y == doctest::Approx(34.0f));

	// save → load → save 稳定
	CHECK(SceneSerializer::toJson(fresh.get())["systems"] == saved["systems"]);
}

TEST_CASE("serialize: 旧文件无 systems 字段时默认物理系统保留默认值") {
	SHIT_TEST_ENGINE_READY();

	json legacy = { { "version", SceneSerializer::kVersion }, { "objects", json::array() } };
	auto fresh = makeScene("Legacy");
	SceneSerializer::fromJson(legacy, fresh.get());

	auto* physics = fresh->getSystem<PhysicsSystem2D>();
	REQUIRE(physics != nullptr);   // init 注册的默认系统不会被无 systems 的旧文件移除
	CHECK(physics->getGravity().y == doctest::Approx(320.0f));
	CHECK(physics->getPixelsPerMeter() == doctest::Approx(32.0f));
}
