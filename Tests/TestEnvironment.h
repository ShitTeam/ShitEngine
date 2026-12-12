#pragma once

// ============================================================================
// 测试环境引导
//
// 引擎的「非图形部分」（TypeRegistry / Scene / SceneSerializer / ResourceManager
// 的路径解析）在没有 SDL_Init 的情况下即可使用；本头提供一个幂等的一次性引导，
// 在每个 TEST_CASE 开头调用即可（首次真正执行，之后只是读一个 static bool）。
//
// 刻意不调 Shit::Game::Init()：它会 SDL_Init + 建窗口 + 建渲染器，CI 是 headless
// 环境，那样子必定失败。
// ============================================================================

namespace ShitTest {

	/// @brief 初始化日志 + 注册全部引擎反射类型（进程内只执行一次，幂等）
	void BootstrapEngine();

} // namespace ShitTest

/// 在每个 TEST_CASE 开头放一行：SHIT_TEST_ENGINE_READY();
#define SHIT_TEST_ENGINE_READY() ::ShitTest::BootstrapEngine()
