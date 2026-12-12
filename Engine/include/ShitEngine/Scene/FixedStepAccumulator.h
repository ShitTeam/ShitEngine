#pragma once

#include "ShitEngine/Core/Core.h"

namespace Shit {

	/**
	 * @brief 固定步长累加器 —— Scene 固定步循环的纯逻辑内核
	 *
	 * 从 `Scene::update()` 提取，目的：
	 *   1. 让「60Hz 节拍 / 单帧最多 N 步 / 暂停冻结 / 防死亡螺旋钳制」这些**语义**
	 *      能脱离 SDL 与场景对象做单元测试（此前这段逻辑埋在 483 行的 Scene.cpp 里，
	 *      只能靠人肉跑游戏观察，是全引擎最容易被重构改坏的时序契约）；
	 *   2. 让未来多个驱动源（Runtime 主循环、编辑器预览 tick、托管脚本宿主）
	 *      共享同一份累加语义，而不是各写一遍。
	 *
	 * 不依赖 SDL、不依赖 Time / Scene，纯数值状态机。
	 *
	 * 用法（对应 Scene::update 的固定步阶段）：
	 * @code
	 * FixedStepAccumulator acc;                       // 默认 60Hz、单帧最多 3 步
	 * const int steps = acc.advance(deltaTime);       // 本渲染帧应执行的固定步数
	 * for (int i = 0; i < steps; ++i) runFixedUpdate(FIXED_TIME_STEP);
	 * @endcode
	 */
	class SHIT_API FixedStepAccumulator {
	public:
		static constexpr float kDefaultStep = 1.0f / 60.0f; ///< 默认固定步长（秒）
		static constexpr int   kDefaultMaxSteps = 3;        ///< 默认单帧最大步数（防死亡螺旋）

		FixedStepAccumulator(float step = kDefaultStep, int maxStepsPerFrame = kDefaultMaxSteps)
			: m_step(step)
			, m_maxSteps(maxStepsPerFrame > 0 ? maxStepsPerFrame : 1) {
			// 步长必须为正，否则 advance 会死循环（0）或产生负步数（负值）
			if (!(m_step > 0.0f)) m_step = kDefaultStep;
		}

		/**
		 * @brief 推进一个渲染帧，返回本帧应执行的固定步数
		 *
		 * 语义（与原 Scene::update 内联实现逐条对齐）：
		 *   - 累积 `deltaTime` 后，按 `step` 切分出整数步；
		 *   - 单帧最多返回 `maxStepsPerFrame` 步（低帧率时超出部分被丢弃，
		 *     表现为慢动作而非穿透——防止卡顿后物理爆发）；
		 *   - 结算后若剩余累积仍超过 `step * maxStepsPerFrame`，直接钳到该上限
		 *     （断点调试 / 长时间卡顿后不会积攒出海量待跑步数）；
		 *   - `deltaTime <= 0`（首帧、暂停恢复、时钟回拨）视为半帧逻辑：不产生步数、
		 *     也不污染累积器。
		 *
		 * @param deltaTime 本渲染帧耗时（秒）
		 * @return 本帧应执行的固定步数（0..maxStepsPerFrame）
		 */
		int advance(float deltaTime) {
			if (!(deltaTime > 0.0f)) return 0;

			m_accumulator += deltaTime;

			int steps = 0;
			while (m_accumulator >= m_step && steps < m_maxSteps) {
				m_accumulator -= m_step;
				++steps;
			}

			// 防累积器无限增长：超出上限即丢弃（进入慢动作而非穿透）
			const float cap = m_step * static_cast<float>(m_maxSteps);
			if (m_accumulator > cap) m_accumulator = cap;

			return steps;
		}

		/// @brief 步长（秒）
		float getStep() const { return m_step; }
		/// @brief 单帧最大步数
		int getMaxStepsPerFrame() const { return m_maxSteps; }
		/// @brief 当前累积但尚未凑够一整步的时间（秒）
		float getAccumulator() const { return m_accumulator; }
		/// @brief 累积器上限（= step * maxSteps）
		float getCap() const { return m_step * static_cast<float>(m_maxSteps); }

		/// @brief 清空累积（切场景 / 暂停恢复 / 单步调试后调用，避免积压时间一次性爆发）
		void reset() { m_accumulator = 0.0f; }

		/// @brief 精度容差：浮点累积会引入微小误差，判断「是否还有余量」时用
		bool hasPendingStep() const { return m_accumulator + 1e-6f >= m_step; }

	private:
		float m_step;          ///< 固定步长（秒）
		int   m_maxSteps;      ///< 单帧最大步数
		float m_accumulator = 0.0f; ///< 累积时间（秒）
	};

} // namespace Shit
