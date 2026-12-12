#ifdef _WIN32
	#ifndef NOMINMAX
		#define NOMINMAX
	#endif
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#include <Windows.h>
#endif

#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Core/EngineContext.h"

#include "ShitEngine/Core/Game.h"

#include "ShitEngine/Core/Log.h"
#include "ShitEngine/Core/Time.h"
#include "ShitEngine/Resource/ResourceManager.h"
#include "ShitEngine/Core/Window.h"
#include "ShitEngine/Input/Input.h"
#include "ShitEngine/Core/Config.h"
#include "ShitEngine/Render/Renderer.h"
#include "ShitEngine/Scene/SceneManager.h"
#include "ShitEngine/Audio/AudioPlayer.h"
#include "ShitEngine/Event/EventBus.h"
#include "ShitEngine/Core/TextInputGate.h"
#include "ShitEngine/Reflection/TypeRegistry.h"
#include "ShitEngine/Reflection/EngineTypes.h"

// 自动生成的反射注册代码（由 ReflectionScanner 生成）
#include "reflection/ReflectionRegisterAll.h"

namespace Shit {
	// 公开入口：把生成代码的可见性收敛在引擎内（见 EngineTypes.h 说明）
	void RegisterEngineReflectedTypes() {
		RegisterAllReflectedTypes();
	}

	Game::Game() = default;
	Game::~Game() = default;

	bool Game::init()
	{
		if (m_isInited) return true;  // 幂等：防止失败重试/Destroy 后再次初始化重复创建子系统

		// 初始化日志系统
		if (!Log::Init()) return false;

		// 初始化配置
		if (!Config::Init()) return false;

		// 初始化反射系统内置类型
		TypeRegistry::InitBuiltinTypes();

	// 注册所有 SHIT_REFLECT 标记的引擎类型（由 ReflectionScanner 生成）
		RegisterEngineReflectedTypes();

		// 初始SDL3
		if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
			ST_CORE_ERROR("SDL 初始化失败: {0}", SDL_GetError());
			return false;
		}

		// 初始化窗口
		if (!Window::Init()) { SDL_Quit(); return false; }

		// 初始化渲染器
		if (!Renderer::Init()) { Window::Destroy(); SDL_Quit(); return false; }

		// 初始化 Time
		Time::Init();

		// 应用配置文件中的目标帧率
		Time::SetTargetFPS(Config::GetWindowConfig().targetFPS);

		// 初始化资源管理器
		ResourceManager::Init();

		// 初始化音频播放器
		if (!AudioPlayer::Init()) {
			ST_CORE_WARN("音频系统初始化失败，音频功能将不可用");
		}

		// 预编译 settings.json 中的 inputMappings（Config 已加载）
		Input::InitMappings();

		m_isInited = true;
		return true;
	}

	void Game::run()
	{
		SDL_Event event;
		m_isRunning = true;
		ST_CORE_INFO("游戏开始运行");

		while (Window::IsOpen())
		{
			// 先处理事件（包括窗口关闭事件），再更新 Time，确保关闭立即响应
			while (SDL_PollEvent(&event))
			{
				Window::HandleEvent(event);

				// 文本输入聚焦时优先转发：编辑/导航/失焦键被消费后不再进入全局 Input，
				// 避免打字时误触发绑定到这些键的游戏动作（如菜单导航、角色移动）
				bool consumed = TextInputGate::HandleEvent(event);
				if (!consumed) {
					Input::HandleEvent(event);
				}
			}

			if (!Window::IsOpen()) break;

			Time::Update(); //计算上一帧到当前帧的时间差

			//ST_CORE_DEBUG("测试");

			// 派发事件（缓冲队列在统一时刻处理，避免递归派发与迭代器失效）
			EventBus::ProcessEvents();

			SceneManager::Update();

			// 帧末翻页：必须在 SceneManager::Update（读输入）之后
			Input::Update();

			// 更新音频：清理已播完的 track，避免内存泄漏与 group 悬空指针
			AudioPlayer::Update();

			// 所有画面绘制（游戏世界 + UI）完成后统一刷新缓冲区
			Renderer::Present();
		}

		m_isRunning = false;
		ST_CORE_INFO("游戏已退出");
	}

	void Game::destroy() {
		// 按依赖逆序清理子系统，避免静态单例在 SDL_Quit 后析构导致 UB。
		// init() 中途失败（SDL/Window/Renderer 等）时，各子系统内部已做空指针保护，
		// 这里依然能安全清理"已创建的部分"，不崩溃。
		EventBus::ClearAll();
		SceneManager::Destroy(); // 在 SDL_Quit 之前销毁场景，确保组件清理时 SDL 仍然可用
		AudioPlayer::Destroy();
		// 资源管理器：在 SDL_Quit 之前释放所有纹理/Font/Audio缓存
		ResourceManager::Destroy();
		// 渲染器：在 SDL_Quit 之前释放 SDL_Renderer
		Renderer::Destroy();
		Window::Destroy(); // 销毁窗口
		SDL_Quit();

		// 重置初始化标志：Destroy 后允许在同一上下文上重新 Init()（引擎状态回到未初始化）
		m_isInited = false;
		m_isRunning = false;
		m_isPaused = false;   // init() 不复位暂停态，Destroy 时一并复位防"重开后静默冻结"
	}

	Game& Game::GetInstance() {
		return EngineContext::current().game;
	}
}
