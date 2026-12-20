#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Component/Behavior.h"

#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/System/BehaviorSystem.h"

namespace Shit {

	void Behavior::onCreate() {
		Component::onCreate();
	}

	void Behavior::onStart() {}
	void Behavior::onUpdate() {}

	// 固定步回调默认空实现：不需要固定步逻辑的行为无需覆写（Scene 固定步循环经 BehaviorSystem 驱动）
	void Behavior::onFixedUpdate(float /*fixedDt*/) {}

	// 碰撞回调默认空实现：子类按需覆写
	void Behavior::onCollisionEnter(GameObject*) {}
	void Behavior::onCollisionStay(GameObject*) {}
	void Behavior::onCollisionExit(GameObject*) {}

	void Behavior::onDetach() {
		Component::onDetach();   // 基类统一向 Scene 广播卸下（BehaviorSystem 注销 + 清 m_isRegistered）
		m_isStarted = false;
	}

	void Behavior::onDestroy() {
		Component::onDestroy();
	}
}
