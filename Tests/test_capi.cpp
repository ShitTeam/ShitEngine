// ============================================================================
// C ABI 冒烟测试的 C++ 侧入口（把 capi_smoke.c 接进 doctest）
//
// 为什么需要这一层薄壳：
//   `capi_smoke.c` 必须由**C 编译器**编译，它的唯一价值就是证明
//   `ShitEngine/CApi/ShitApi.h` 是合法 C 头。若把它直接编进 C++ 的测试可执行，
//   那它就成了「C++ 编译的一段 C 风格代码」——头文件里混进 C++ 语法照样能过，
//   整个测试的立论就没了。
//
//   所以构建上是两个编译单元（见 Tests/CMakeLists.txt 的 LANGUAGE C 设置）：
//     capi_smoke.c  → C 编译（-std=c11）
//     本文件        → 只声明 extern "C" 入口并包成 TEST_CASE
//   链接进同一个可执行，共享同一个 main 与已初始化的反射表。
//
// 两个 TEST_CASE 刻意分开，且「无场景」在前：
//   `SceneManager` 是进程级静态的，场景一旦装上就不会自己掉——同一 TEST_CASE
//   的两个 SUBCASE 之间会串味。拆成两个 TEST_CASE 后，顺序由 doctest 的执行
//   顺序（文件内从上到下）保证，不需要任何清场仪式。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>
#include <ShitEngine/CApi/ShitApi.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

extern "C" {
	/// @brief C 编译的冒烟入口（实现在 capi_smoke.c）。返回失败项数。
	/// @param expect_scene 调用方是否保证此刻有当前场景（决定断言方向）
	int capi_smoke_entry(int expect_scene);
	/// @brief C 侧实际执行的断言总数（用于判断它真的跑了，而不是早退）
	int capi_smoke_checks(void);
}

namespace {

	/// @brief 写一个最小 .scene 到临时目录，返回路径
	///
	/// 为什么绕这一圈而不直接 `scene->createGameObject(...)`：
	/// `SceneManager` 只公开 `LoadSceneFromFile`（单一场景模型的唯一入口，
	/// 见 AGENTS.md），没有 `setCurrentScene`。测试若去够私有成员，就绕开了
	/// 真实加载路径；而从文件加载顺便把 `Scene_LoadFromFile` 本身也验证了。
	std::string writeTempScene(const char* name) {
		namespace fs = std::filesystem;
		const fs::path dir = fs::temp_directory_path() / "shitengine_capi_smoke";
		std::error_code ec;
		fs::create_directories(dir, ec);

		const fs::path path = dir / (std::string(name) + ".scene");
		std::ofstream out(path);
		// Vector2 在 JSON 里是**两元素数组**（`FieldCodec` 的约定：`[x, y]`），
		// 不是 `{ "x": .., "y": .. }` 对象——写成对象会被判为无法恢复并打 WARN，
		// 字段保持默认值（这正是第一次跑这个测试时看到的现象）。
		out << R"({
  "version": 2,
  "objects": [
    { "name": "SmokeTarget", "parent": -1, "data": [ { "type": "TransformComponent", "fields": { "m_position": [1.0, 2.0] } } ] },
    { "name": "SmokeParent", "parent": -1, "data": [ { "type": "TransformComponent", "fields": {} } ] },
    { "name": "SmokeChild",  "parent": 1,  "data": [ { "type": "TransformComponent", "fields": {} } ] }
  ]
})";
		out.close();
		return path.string();
	}

} // namespace

// ── 无场景形态：纯 C 宿主的启动早期就是这样的 ──────────────────────────────
TEST_CASE("capi: ShitApi.h 是合法 C11 头（由 C 编译器验证）") {
	SHIT_TEST_ENGINE_READY();

	// 这一段顺带验证「没走 Game::Init 也能用 C ABI」——纯 C 宿主正是这个形态。
	REQUIRE(Shit_GetApi(SHIT_CAPI_ABI_VERSION) != nullptr);

	// 前提：此刻没有场景。若有（别的测试留下的），本用例的"降级"断言就假了。
	REQUIRE(Shit::SceneManager::GetCurrentScene() == nullptr);

	const int failures = capi_smoke_entry(0 /* expect_scene = false */);
	CHECK(failures == 0);
	// 断言数下限：防止"函数第一行 return 了"这种假绿。
	CHECK(capi_smoke_checks() >= 60);
}

// ── 有场景形态：端到端往返（建对象 / 设位置 / 读回来 / 组件枚举） ─────────
TEST_CASE("capi: 有场景时端到端往返") {
	SHIT_TEST_ENGINE_READY();

	const std::string scenePath = writeTempScene("CapiSmoke");

	// 用 C ABI 自己加载场景——顺便验证 Scene_LoadFromFile。
	const ShitApiTable* api = Shit_GetApi(SHIT_CAPI_ABI_VERSION);
	REQUIRE(api != nullptr);
	REQUIRE(api->Scene_LoadFromFile(scenePath.c_str()) == SHIT_TRUE);

	REQUIRE(Shit::SceneManager::GetCurrentScene() != nullptr);

	// 4 个对象：.scene 里写了 3 个 + `SceneSerializer` 的相机兜底自动补的
	// `game_camera`（场景内没有已启用相机时必然注入，见 SceneSerializer 的
	// 文档与 test_serialization.cpp 的相机兜底用例）。**不是** 3——
	// 这条断言最初写成 3，跑起来才发现兜底相机，正好证明这些断言有用。
	CHECK(api->Scene_GetGameObjects(nullptr, 0) == 4);

	// 场景名取文件名（去扩展名）——SceneManager 的既定行为。
	char nameBuffer[128] = {};
	api->Scene_GetName(nameBuffer, sizeof(nameBuffer));
	CHECK(std::string(nameBuffer) == "CapiSmoke");

	const int failures = capi_smoke_entry(1 /* expect_scene = true */);
	CHECK(failures == 0);
	CHECK(capi_smoke_checks() >= 100);

	// 清场：给后续测试留一个干净的进程状态。
	// 卸载场景走"加载一个空场景"——同样只用公开入口。
	const std::string emptyPath = writeTempScene("CapiSmokeEmpty");
	CHECK(api->Scene_LoadFromFile(emptyPath.c_str()) == SHIT_TRUE);
}
