// ============================================================================
// 测试入口（doctest main）
//
// 唯一的 DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN 定义点。其余 test_*.cpp 只写
// TEST_CASE，不定义 main。
//
// 刻意**不**调用 Shit::Game::Init()：那会 SDL_Init + 建窗口 + 建渲染器，
// 在 CI（headless）上必失败。测试只使用「无 GPU/声卡依赖」的引擎能力：
//   - TypeRegistry / FieldCodec / TypeInfo（纯数据）
//   - Scene / GameObject / Component（纯对象模型）
//   - SceneSerializer / Prefab（纯 JSON 变换）
//   - FixedStepAccumulator（纯数值）
//   - ResourceManager::ResolveAssetPath（纯路径字符串）
// ============================================================================

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <mutex>

namespace ShitTest {

	void BootstrapEngine() {
		// 函数内 static：首次调用构造，进程退出时析构。
		// std::call_once 而非裸 static 局部变量，是为了让「初始化失败」这件事
		// 也只发生一次——避免多线程/多次调用时重复打日志。
		static std::once_flag flag;
		std::call_once(flag, [] {
			// 日志：测试里大量走 ST_CORE_WARN（如"字段无法从 JSON 恢复"），
			// 不初始化会是空指针静默跳过。同时验证「Log::Init 之前调用静默跳过」
			// 这条契约（引擎各处构造函数都会打日志）。
			Shit::Log::Init();

			// 内置标量类型：Game::Init() 里会调，测试不拉起 Game 故须显式调用。
			// 缺了它，按 "float"/"std::string" 等类型名查询会全部落空。
			Shit::TypeRegistry::InitBuiltinTypes();

			// 反射表：注册引擎全部 SHIT_REFLECT 类型。
			// 这是本夹具唯一的全局副作用，必须在任何 Reflection 查询前完成。
			Shit::RegisterEngineReflectedTypes();
		});
	}

} // namespace ShitTest
