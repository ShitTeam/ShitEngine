#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Scene/SceneSerializer.h"

namespace Shit {

	// ── SHIT_API 类的 static constexpr 成员的类外定义 ──────────────────
	//
	// 这些常量标了 `static constexpr`（C++17 起隐式 inline，本不需要类外定义），
	// 但所属类标了 `SHIT_API`：Windows 上消费方看到 `__declspec(dllimport)`，
	// 一旦表达式**绑定到它的引用**（doctest 的 CHECK 取 const&、模板推导等）
	// 即构成 odr-use，需要真实符号，否则链接报 `__imp__...` 未定义。
	//
	// 定义放在引擎 TU（以 SHIT_EXPORTS 编译）中，符号随 DLL 导出，
	// SDK 消费者与单元测试均可引用。
	constexpr int SceneSerializer::kVersion;
	constexpr int SceneSerializer::kMinSupportedVersion;

} // namespace Shit
