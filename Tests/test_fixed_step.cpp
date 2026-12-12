// ============================================================================
// 固定步长时序（FixedStepAccumulator）
//
// 这些用例锁住的是引擎最容易被重构改坏的时序契约（60Hz 节拍、单帧步数上限、
// 防死亡螺旋钳制、暂停/切场景的清零）。此前这段逻辑内联在 Scene::update() 里，
// 只能靠跑游戏肉眼观察；现在提取为纯数值状态机后可精确断言。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

using Shit::FixedStepAccumulator;

namespace {
	constexpr float kStep = FixedStepAccumulator::kDefaultStep;   // 1/60
	constexpr int   kMax  = FixedStepAccumulator::kDefaultMaxSteps; // 3
}

TEST_CASE("fixedstep: 默认参数是 60Hz / 单帧最多 3 步") {
	FixedStepAccumulator acc;
	CHECK(acc.getStep() == doctest::Approx(1.0f / 60.0f));
	CHECK(acc.getMaxStepsPerFrame() == 3);
	CHECK(acc.getAccumulator() == doctest::Approx(0.0f));
}

TEST_CASE("fixedstep: 单帧恰好一步") {
	FixedStepAccumulator acc;
	CHECK(acc.advance(kStep) == 1);
	// 精确消耗后不应有残留
	CHECK(acc.getAccumulator() == doctest::Approx(0.0f));
}

TEST_CASE("fixedstep: 不足一步不产生步数，但累积到下一帧") {
	FixedStepAccumulator acc;
	const float half = kStep * 0.5f;
	CHECK(acc.advance(half) == 0);
	CHECK(acc.getAccumulator() == doctest::Approx(half));
	// 再半帧刚好凑满一步
	CHECK(acc.advance(half) == 1);
}

TEST_CASE("fixedstep: 高帧率下多数渲染帧不跑固定步") {
	// 144Hz 渲染（dt≈6.94ms）对 60Hz 固定步：应每 2~3 帧产生 1 步，
	// 且 100 帧内总步数≈ 100 * 60/144 ≈ 41~42
	FixedStepAccumulator acc;
	int total = 0;
	const float dt = 1.0f / 144.0f;
	for (int i = 0; i < 100; ++i) total += acc.advance(dt);

	const int expected = static_cast<int>(100.0f * 60.0f / 144.0f);
	CHECK(total >= expected - 1);
	CHECK(total <= expected + 1);
}

TEST_CASE("fixedstep: 低帧率一帧连跑多步，但受单帧上限约束") {
	FixedStepAccumulator acc;
	// 一帧 100ms：理论上够 6 步，但上限 3 步
	CHECK(acc.advance(0.1f) == kMax);
	// 剩余累积被钳到 cap（= step * maxSteps），不会跨帧持续放大
	CHECK(acc.getAccumulator() <= acc.getCap() + 1e-6f);
}

TEST_CASE("fixedstep: 长时间卡顿后累积器不会积攒出海量待跑步数") {
	// 模拟断点停留：连续 10 帧各 1 秒
	FixedStepAccumulator acc;
	for (int i = 0; i < 10; ++i) {
		CHECK(acc.advance(1.0f) == kMax);          // 每帧都被上限挡住
		CHECK(acc.getAccumulator() <= acc.getCap() + 1e-6f);
	}
	// 卡顿恢复后的下一帧仍然是 3 步，不会"爆发"成几十步
	CHECK(acc.advance(kStep) <= kMax);
}

TEST_CASE("fixedstep: deltaTime <= 0 不产生步数也不污染累积器") {
	FixedStepAccumulator acc;
	CHECK(acc.advance(0.0f) == 0);
	CHECK(acc.advance(-0.016f) == 0);
	CHECK(acc.getAccumulator() == doctest::Approx(0.0f));
}

TEST_CASE("fixedstep: reset 清空累积（切场景/暂停恢复用）") {
	FixedStepAccumulator acc;
	acc.advance(kStep * 0.9f);
	CHECK(acc.getAccumulator() > 0.0f);
	acc.reset();
	CHECK(acc.getAccumulator() == doctest::Approx(0.0f));
	// 清零后需要重新凑满一步
	CHECK(acc.advance(kStep * 0.5f) == 0);
}

TEST_CASE("fixedstep: 长跑 1000 帧总步数与墙钟时间一致（无漂移）") {
	// 60Hz 渲染 1000 帧，每帧 dt 恰为 1/60：应得 1000 步
	FixedStepAccumulator acc;
	int total = 0;
	for (int i = 0; i < 1000; ++i) total += acc.advance(kStep);
	CHECK(total == 1000);
}

TEST_CASE("fixedstep: 非法步长回退默认值（防死循环/负步数）") {
	FixedStepAccumulator zero(0.0f, 3);
	CHECK(zero.getStep() == doctest::Approx(FixedStepAccumulator::kDefaultStep));
	CHECK(zero.advance(0.1f) > 0);

	FixedStepAccumulator neg(-1.0f, 3);
	CHECK(neg.getStep() == doctest::Approx(FixedStepAccumulator::kDefaultStep));
}

TEST_CASE("fixedstep: 非法单帧步数夹到 1（上限不能为 0，否则永不推进）") {
	FixedStepAccumulator acc(kStep, 0);
	CHECK(acc.getMaxStepsPerFrame() == 1);
	CHECK(acc.advance(1.0f) == 1);
}

TEST_CASE("fixedstep: Scene 常量与累加器默认值保持同源") {
	// 这两处曾经各写一份字面量（1.0f/60.0f 与 3），改一处漏一处即静默漂移
	CHECK(Shit::Scene::FIXED_TIME_STEP == doctest::Approx(FixedStepAccumulator::kDefaultStep));
	CHECK(Shit::Scene::MAX_FIXED_STEPS_PER_FRAME == FixedStepAccumulator::kDefaultMaxSteps);
}
