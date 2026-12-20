// ============================================================================
// 场景 / 对象模型语义
//
// 锁住几处容易回归的硬约束：
//   - 每种组件每对象唯一；getComponent 按类型精确查找
//   - 层级 active 级联（Unity 语义）
//   - 删除是延迟的，迭代中删对象不崩
//   - generation 代数的递增时机（编辑器同步完全依赖它）
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <set>

using namespace Shit;

namespace {
	std::unique_ptr<Scene> makeScene(const char* name = "S") {
		auto scene = std::make_unique<Scene>(name);
		scene->init();
		return scene;
	}

	/// 临时把引擎切到"运行态"（等价 Runtime 主循环 / 编辑器播放），离开作用域复位。
	/// 运行态下对象的创建/删除语义此前完全没有测试覆盖。
	struct RunningModeGuard {
		RunningModeGuard() { Game::SetIsRunning(true); }
		~RunningModeGuard() { Game::SetIsRunning(false); }
		RunningModeGuard(const RunningModeGuard&) = delete;
		RunningModeGuard& operator=(const RunningModeGuard&) = delete;
	};
}

TEST_CASE("scene: createGameObject 立即入容器（非运行态）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	CHECK(scene->getGameObjects().empty());

	auto* go = scene->createGameObject("A");
	REQUIRE(go != nullptr);
	CHECK(scene->getGameObjects().size() == 1);
	CHECK(go->getScene() == scene.get());
	// 创建即入容器（运行态与编辑态一致，见下方运行态用例）
}

TEST_CASE("scene: 运行态创建即属于场景（getScene / 入容器 / contains）") {
	SHIT_TEST_ENGINE_READY();
	RunningModeGuard running;

	auto scene = makeScene();
	auto* go = scene->createGameObject("Runtime");

	// 旧实现：运行态新对象的 m_scene 到帧末才写入，当帧 getScene() 返回 nullptr
	CHECK(go->getScene() == scene.get());
	CHECK(scene->getGameObjects().size() == 1);
	CHECK(scene->containsGameObject(go));
	CHECK(scene->findGameObjectByName("Runtime") == go);
	CHECK(scene->collectGameObjects().size() == 1);
}

TEST_CASE("scene: 运行态新建对象当帧可挂到已有父对象下") {
	SHIT_TEST_ENGINE_READY();
	RunningModeGuard running;

	auto scene = makeScene();
	auto* parent = scene->createGameObject("Parent");
	auto* child = scene->createGameObject("Child");   // 旧实现：m_scene 为空到帧末

	child->setParent(parent);                         // 旧实现：跨场景检查拒绝（nullptr != scene）
	CHECK(child->getParent() == parent);
	REQUIRE(parent->getChildren().size() == 1);
	CHECK(parent->getChildren()[0] == child);

	// 先建子、后建父的顺序同样立即成立，且不串到别的父对象
	auto* orphan = scene->createGameObject("Orphan");
	auto* lateParent = scene->createGameObject("LateParent");
	orphan->setParent(lateParent);
	CHECK(orphan->getParent() == lateParent);
	CHECK(parent->getChildren().size() == 1);
}

TEST_CASE("scene: 运行态 addComponent 立即 onAttach 并被系统认领") {
	SHIT_TEST_ENGINE_READY();
	RunningModeGuard running;

	auto scene = makeScene();
	auto* go = scene->createGameObject("Runner");
	auto* behavior = go->addComponent<Behavior>();
	REQUIRE(behavior != nullptr);
	// 旧实现：m_scene 为空 → onAttach 被跳过 → 帧末 setScene 才补；当帧 isRegistered 为 false
	CHECK(behavior->isRegistered());

	// 同一帧 update flush BehaviorSystem 的待处理队列 → 首次 onStart
	scene->update();
	CHECK(behavior->isStarted());
}

TEST_CASE("scene: 运行态删除仍延迟到帧末（update 统一清理）") {
	SHIT_TEST_ENGINE_READY();
	RunningModeGuard running;

	auto scene = makeScene();
	auto* go = scene->createGameObject("Doomed");
	go->addComponent<TransformComponent>();

	scene->removeGameObject(go);
	// 运行态：只标记，不立即释放——回调里的代码仍可安全引用/遍历
	CHECK(scene->containsGameObject(go));
	CHECK(scene->getGameObjects().size() == 1);

	scene->update();
	CHECK(scene->getGameObjects().empty());
	CHECK_FALSE(scene->containsGameObject(go));
}

TEST_CASE("scene: 同名对象可共存，findGameObjectByName 返回首个") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* first = scene->createGameObject("Dup");
	auto* second = scene->createGameObject("Dup");
	REQUIRE(first != nullptr);
	REQUIRE(second != nullptr);
	REQUIRE(first != second);

	CHECK(scene->findGameObjectByName("Dup") == first);
	CHECK(scene->findGameObjectByName("Nope") == nullptr);
}

TEST_CASE("scene: 每种组件每对象唯一，重复添加返回已有实例") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");

	auto* t1 = go->addComponent<TransformComponent>();
	REQUIRE(t1 != nullptr);
	auto* t2 = go->addComponent<TransformComponent>();
	CHECK(t2 == t1);   // 复用，不再新建
	CHECK(go->getComponents().size() == 1);
}

TEST_CASE("scene: getComponent / hasComponent 语义") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");

	CHECK_FALSE(go->hasComponent<TransformComponent>());
	CHECK(go->getComponent<TransformComponent>() == nullptr);

	auto* t = go->addComponent<TransformComponent>();
	CHECK(go->hasComponent<TransformComponent>());
	CHECK(go->getComponent<TransformComponent>() == t);
	CHECK(go->getComponent<SpriteRenderer>() == nullptr);   // 未添加
}

TEST_CASE("scene: removeComponent 后生命周期回调与查找同步") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");
	go->addComponent<TransformComponent>();
	const uint64_t uuid = go->getComponent<TransformComponent>()->getUuid();
	CHECK(scene->componentByUuid(uuid) != nullptr);

	go->removeComponent<TransformComponent>();
	CHECK_FALSE(go->hasComponent<TransformComponent>());
	// UUID 索引必须同步失效（引用字段随即返回 null，永不悬垂）
	CHECK(scene->componentByUuid(uuid) == nullptr);
}

TEST_CASE("scene: active 级联（父失活子随失活）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* parent = scene->createGameObject("P");
	auto* child = scene->createGameObject("C");
	child->setParent(parent);

	CHECK(parent->isActiveInHierarchy());
	CHECK(child->isActiveInHierarchy());

	parent->setActive(false);
	CHECK_FALSE(parent->isActiveInHierarchy());
	CHECK_FALSE(child->isActiveInHierarchy());   // 随父失活
	CHECK(child->isActive());                    // 自身标志不变

	child->setActive(false);
	parent->setActive(true);
	CHECK_FALSE(child->isActiveInHierarchy());   // 自身仍失活
}

TEST_CASE("scene: 层级变更递增 generation（编辑器同步依赖）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* a = scene->createGameObject("A");
	auto* b = scene->createGameObject("B");

	const uint64_t g0 = scene->getGeneration();
	b->setParent(a);
	CHECK(scene->getGeneration() > g0);

	const uint64_t g1 = scene->getGeneration();
	a->setName("A2");
	CHECK(scene->getGeneration() > g1);

	const uint64_t g2 = scene->getGeneration();
	a->setTag("t");
	CHECK(scene->getGeneration() > g2);

	const uint64_t g3 = scene->getGeneration();
	a->setActive(false);
	CHECK(scene->getGeneration() > g3);

	const uint64_t g4 = scene->getGeneration();
	a->addComponent<TransformComponent>();
	CHECK(scene->getGeneration() > g4);
}

TEST_CASE("scene: setParent 拒绝跨场景与自环") {
	SHIT_TEST_ENGINE_READY();

	auto sceneA = makeScene("A");
	auto sceneB = makeScene("B");

	auto* a = sceneA->createGameObject("A1");
	auto* b = sceneB->createGameObject("B1");

	a->setParent(b);                 // 跨场景：拒绝
	CHECK(a->getParent() == nullptr);

	a->setParent(a);                 // 自环：拒绝
	CHECK(a->getParent() == nullptr);

	// 间接环：A→B 后 B.setParent(A) 会形成环，必须拒绝
	auto* a2 = sceneA->createGameObject("A2");
	b = nullptr;
	a->setParent(a2);
	a2->setParent(a);                // 应拒绝
	CHECK(a2->getParent() == nullptr);
}

TEST_CASE("scene: destroy 标记级联子物体") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* parent = scene->createGameObject("P");
	auto* child = scene->createGameObject("C");
	child->setParent(parent);

	CHECK_FALSE(parent->isNeedDestroy());
	CHECK_FALSE(child->isNeedDestroy());

	parent->destroy();
	CHECK(parent->isNeedDestroy());
	CHECK(child->isNeedDestroy());   // 级联标记
}

TEST_CASE("scene: update 处理待销毁对象（帧末统一清理）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Doomed");
	go->addComponent<TransformComponent>();
	REQUIRE(scene->getGameObjects().size() == 1);

	go->destroy();
	scene->update();   // 主循环里由 SceneManager 调用

	CHECK(scene->getGameObjects().empty());
	CHECK(scene->findGameObjectByName("Doomed") == nullptr);
}

TEST_CASE("scene: containsGameObject 用于悬垂指针校验") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");
	CHECK(scene->containsGameObject(go));

	go->destroy();
	scene->update();
	CHECK_FALSE(scene->containsGameObject(go));   // 已释放，不在容器内

	// 其他场景的对象也不算
	auto other = makeScene("Other");
	auto* foreign = other->createGameObject("F");
	CHECK_FALSE(scene->containsGameObject(foreign));
}

TEST_CASE("scene: 系统可注册 / 查询 / 按名注册") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	// init() 已注册默认系统（Behavior / Physics / Render / UI）
	CHECK(scene->hasSystem<BehaviorSystem>());
	CHECK(scene->hasSystem<PhysicsSystem2D>());
	CHECK(scene->hasSystem<RenderSystem>());
	CHECK(scene->hasSystem<UIRenderSystem>());
	CHECK(scene->hasSystems());

	// 按字符串注册（.scene 的 systems[] 走这条路径）
	System* phys = scene->registerSystem("PhysicsSystem2D");
	REQUIRE(phys != nullptr);
	CHECK(scene->hasSystem("PhysicsSystem2D"));
	CHECK(scene->getSystem("PhysicsSystem2D") == phys);

	// 幂等
	CHECK(scene->registerSystem("PhysicsSystem2D") == phys);
}

TEST_CASE("scene: 未注册类型 / 非 System 类型注册失败但不崩") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	CHECK(scene->registerSystem("NoSuchSystemXYZ") == nullptr);
	CHECK(scene->registerSystem("TransformComponent") == nullptr);   // 不是 System
	CHECK(scene->registerSystem("") == nullptr);
}

TEST_CASE("scene: 系统按优先级排序执行") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	// 默认系统 priority: Behavior(0) < Physics(50) < Render(100) < UI(200)
	auto names = scene->getRegisteredSystemTypeNames();
	REQUIRE(!names.empty());

	auto indexOf = [&names](const std::string& n) -> int {
		for (size_t i = 0; i < names.size(); ++i) if (names[i] == n) return static_cast<int>(i);
		return -1;
	};
	const int behavior = indexOf("BehaviorSystem");
	const int physics = indexOf("PhysicsSystem2D");
	const int render = indexOf("RenderSystem");
	REQUIRE(behavior >= 0);
	REQUIRE(physics >= 0);
	REQUIRE(render >= 0);
	CHECK(behavior < physics);   // 行为（施力/设速）先于物理
	CHECK(physics < render);     // 物理先于渲染
}

TEST_CASE("scene: destroy 清空全部对象与系统") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	scene->createGameObject("A")->addComponent<TransformComponent>();
	scene->createGameObject("B")->addComponent<TransformComponent>();
	CHECK(!scene->getGameObjects().empty());

	scene->destroy();
	CHECK(scene->getGameObjects().empty());
	// 查不到即证明对象已全部清空
	CHECK(scene->findGameObjectByName("A") == nullptr);
	CHECK(scene->findGameObjectByName("B") == nullptr);
	CHECK_FALSE(scene->hasSystems());
}

TEST_CASE("scene: 行为组件被 BehaviorSystem 认领") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("B");
	auto* behavior = go->addComponent<Behavior>();
	REQUIRE(behavior != nullptr);

	// 组件 onAttach 会广播给系统认领
	CHECK(behavior->isRegistered());

	// 首帧 update 驱动 onStart（由 BehaviorSystem 内部状态管理）
	scene->update();
	CHECK(behavior->isStarted());
}

// ── 系统注册：内建系统是 init 的固定集合（不再由组件「自愈」拉起）──────────

TEST_CASE("scene: PhysicsSystem2D 是默认系统，空场景也有物理世界；未 init 的场景不隐式注册") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* physics = scene->getSystem<PhysicsSystem2D>();
	REQUIRE(physics != nullptr);
	CHECK(scene->hasSystem("PhysicsSystem2D"));
	CHECK(physics->getPriority() == 50);
	CHECK(physics->getGravity().y == doctest::Approx(320.0f));
	scene->update();   // 没有刚体的物理世界照常可 update

	// 系统集合只由 Scene::init 决定，不再取决于「场景里挂了什么组件」：
	// 未 init 的场景挂 RigidBody2D 不会像旧实现那样自愈注册 PhysicsSystem2D。
	auto bare = std::make_unique<Scene>("Bare");
	CHECK_FALSE(bare->hasSystems());
	auto* go = bare->createGameObject("G");
	go->addComponent<TransformComponent>();
	auto* body = go->addComponent<RigidBody2D>();
	REQUIRE(body != nullptr);
	CHECK_FALSE(bare->hasSystem<PhysicsSystem2D>());
	CHECK_FALSE(body->isRegistered());
	CHECK_FALSE(body->hasValidBody());
}

TEST_CASE("scene: 默认注册的物理系统无需自愈即可认领刚体（晚注册走基类 onAttach 补挂）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("Body");
	go->addComponent<TransformComponent>();
	auto* body = go->addComponent<RigidBody2D>();
	REQUIRE(body != nullptr);
	// 物理世界在 Scene::init 时已创建 → 组件挂载即被认领并建体（不再需要 onAttach 里自愈注册）
	CHECK(body->isRegistered());
	CHECK(body->hasValidBody());
	CHECK(body->getBodyIndex() != 0);

	// 未 init 的场景先挂刚体：此时没有系统可认领（m_isRegistered=false）。
	// 之后补注册 PhysicsSystem2D → System::init 补扫未注册组件 → 基类 onAttach 重新广播 → 认领并建体。
	auto bare = std::make_unique<Scene>("Bare");
	auto* go2 = bare->createGameObject("Body2");
	go2->addComponent<TransformComponent>();
	auto* body2 = go2->addComponent<RigidBody2D>();
	REQUIRE(body2 != nullptr);
	CHECK_FALSE(body2->isRegistered());
	CHECK_FALSE(body2->hasValidBody());
	bare->registerSystem<PhysicsSystem2D>();
	CHECK(body2->isRegistered());
	CHECK(body2->hasValidBody());
}

TEST_CASE("scene: m_isRegistered 表示被系统认领（无系统处理的组件保持 false，可被补扫）") {
	SHIT_TEST_ENGINE_READY();

	auto scene = makeScene();
	auto* go = scene->createGameObject("G");
	auto* transform = go->addComponent<TransformComponent>();
	auto* camera = go->addComponent<CameraComponent>();
	auto* behavior = go->addComponent<Behavior>();
	REQUIRE(transform != nullptr);
	REQUIRE(camera != nullptr);
	REQUIRE(behavior != nullptr);

	// 注册状态由 Component::onAttach 基类统一广播得出：被某个 System 的
	// onComponentAttached 认领才为 true；没有任何系统处理 TransformComponent → false。
	CHECK_FALSE(transform->isRegistered());
	CHECK(camera->isRegistered());    // RenderSystem 认领
	CHECK(behavior->isRegistered());  // BehaviorSystem 认领
}
