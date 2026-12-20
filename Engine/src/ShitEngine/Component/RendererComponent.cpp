#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Component/RendererComponent.h"
#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/Render/RenderSystem.h"
#include "ShitEngine/Scene/Scene.h"

namespace Shit {
	RendererComponent::RendererComponent()
		: m_zIndex(0), m_isVisible(true)
	{
	}

	void RendererComponent::onDestroy() {
		Component::onDestroy();
	}
}
