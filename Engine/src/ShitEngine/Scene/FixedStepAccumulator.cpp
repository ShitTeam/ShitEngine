#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Scene/FixedStepAccumulator.h"
#include "ShitEngine/Scene/Scene.h"

namespace Shit {

	// ── SHIT_API 类的 static constexpr 成员的类外定义 ──────────────────
	//
	// C++17 起 `static constexpr` 静态数据成员隐式 inline，本不需要类外定义。
	// 但类标了 `SHIT_API`：在 Windows 上消费方看到的是 `__declspec(dllimport)`，
	// 一旦某个表达式**绑定到它的引用**（例如 doctest 的 `CHECK(a == b)` 会取
	// `const T&`，或 `std::max` / 模板推导），就构成 odr-use，需要真实符号存在，
	// 否则链接期报 `undefined reference to __imp__...`。
	//
	// 显式定义放在引擎 TU 里（此处以 SHIT_EXPORTS 编译），符号随 DLL 导出，
	// SDK 消费者与单元测试都能正常引用。
	constexpr float FixedStepAccumulator::kDefaultStep;
	constexpr int   FixedStepAccumulator::kDefaultMaxSteps;

	// Scene 的固定步常量直接取累加器默认值（单一真值来源），同样需要类外定义
	constexpr float Scene::FIXED_TIME_STEP;
	constexpr int   Scene::MAX_FIXED_STEPS_PER_FRAME;

} // namespace Shit
