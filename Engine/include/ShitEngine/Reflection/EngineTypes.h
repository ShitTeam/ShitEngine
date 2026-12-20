#pragma once

#include "ShitEngine/Core/Core.h"

namespace Shit {

	/**
	 * @brief 注册全部引擎内置反射类型
	 *
	 * 实现位于 Game.cpp（包含 ReflectionScanner 生成的 ReflectionRegisterAll.h）：
	 * 引擎的生成代码只对 ShitEngine 目标可见（`Engine/generated` 是 PRIVATE include），
	 * 因此外部 TU 无法直接调用 `RegisterAllReflectedTypes()`，必须经本入口。
	 *
	 * 调用时机：
	 *   - `Game::Init()` 内部自动调用（正常流程无需手动调用）；
	 *   - 单元测试：只要「反射表 + 场景」而不想拉起 SDL 窗口/渲染器时直接调用；
	 *   - 托管脚本宿主：初始化托管类型注册前，需先确保引擎类型已在注册表中。
	 *
	 * 注意：TypeRegistry 是 per-EngineContext 的，注册结果落在当前上下文；
	 * 多上下文场景下需在每个上下文各自调用一次。
	 */
	SHIT_API void RegisterEngineReflectedTypes();

} // namespace Shit
