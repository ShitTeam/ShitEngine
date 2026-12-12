#include <ShitEngine.h>

#include <nlohmann/json.hpp>

#include <fstream>

#ifdef _WIN32
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <Windows.h>
    #include <filesystem>
#else
    #include <unistd.h>
#endif

/// 把进程 CWD 切到 exe 所在目录（P18 导出游戏：
/// 引擎所有加载——场景/纹理/字体/插件/config.json——相对 CWD；
/// 切目录后游戏包任意位置双击/启动均可运行，不受调用方 CWD 影响）。
/// 仓库内从 bin/ 启动的旧方式 CWD 本就等于 exe 目录，行为不变。
static void chdirToExecutableDir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0) {
        const std::filesystem::path exe(buf);
        SetCurrentDirectoryW(exe.parent_path().c_str());
    }
#else
    // Linux: /proc/self/exe；macOS 同路径可用（Mach-O 也支持）
    char buf[4096] = {};
    const ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) {
        buf[len] = '\0';
        std::string path(buf);
        const size_t slash = path.find_last_of('/');
        if (slash != std::string::npos) {
            path.resize(slash);   // 去文件名 → exe 目录
            if (path.empty()) path = "/";
            chdir(path.c_str());
        }
    }
#endif
}

/// 加载空场景兜底：写临时 .scene 文件，走 LoadSceneFromFile 统一路径（相机兜底由 SceneSerializer::fromJson 统一处理）。
/// 与正常场景加载共用同一加载器——编辑/运行/切关三路合一，确保加载行为一致。
static bool loadEmptySceneFallback() {
    const nlohmann::json emptyScene = {
        {"version", 2},
        {"objects", nlohmann::json::array()}
    };
    std::error_code ec;
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path(ec);
    if (ec) { ST_CORE_ERROR("获取临时目录失败"); return false; }
    const std::filesystem::path tempPath = tempDir / "empty_preview.scene";
    {
        std::ofstream ofs(tempPath.string());
        if (!ofs.is_open()) { ST_CORE_ERROR("无法创建临时场景文件"); return false; }
        ofs << emptyScene.dump(2);
    }
    const bool ok = Shit::SceneManager::LoadSceneFromFile(tempPath.string());
    std::filesystem::remove(tempPath, ec);
    return ok;
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
#endif
    chdirToExecutableDir();   // 游戏包任意位置运行：CWD → exe 所在目录（P18）
    // 1. 初始化引擎（日志 / 配置 / 反射内置类型 / SDL / 窗口 / 渲染器 ...）
    if (!Shit::Game::Init()) {
        ST_CORE_ERROR("Game initialization failed");
        return 1;
    }

    // 2. 加载插件（脚本库：只注册反射类型，不搭建场景；PluginManager 由引擎提供）
    Shit::PluginManager pluginManager;
    pluginManager.LoadFromConfig("config.json");
    pluginManager.RegisterAllTypes();

    // 3. 从 .scene 文件加载场景（config.json 顶层 "scene" 字段，启动/切关共用一套加载器）
    nlohmann::json config;
    {
        std::ifstream cf("config.json");
        if (cf.is_open()) {
            try { cf >> config; }
            catch (const std::exception& e) {
                ST_CORE_WARN("配置文件解析失败（继续按空场景启动）: {}", e.what());
            }
        }
    }

    // 2.5 C# 脚本宿主（Phase 3.4/3.6）—— **必须在场景加载之前**
    //
    // 顺序不可换：`.scene` 里的托管组件按类型名（`SamplePlayer` 之类）反序列化，
    // 而那个名字只有在宿主加载完、类型被翻译进 `TypeRegistry` 之后才存在。
    // 放在 LoadSceneFromFile 之后 → 场景里所有 C# 组件都"查不到类型"，
    // 结果是对象在、组件没了，而引擎不会报错（未知类型历来按跳过处理）。
    //
    // 判定依据是 `scriptAssembly` 字段而不是"exe 旁边有没有 ShitScriptHost.dll"：
    // C++ 插件的包里也会有宿主 DLL（SDK 整体安装），但那些项目不该启动 CLR ——
    // 白起一个运行时只为发现没脚本可跑。
    const std::string scriptAssembly = config.value("scriptAssembly", "");
    if (!scriptAssembly.empty()) {
        // 宿主 DLL 与 exe 同目录（导出包的平铺布局；chdirToExecutableDir 已保证
        // CWD 就是 exe 目录，所以相对路径可直接用 —— 但这里仍显式取绝对路径，
        // 因为 `LoadLibrary` 的搜索路径包含 CWD 之外的一串目录，而我们要的是
        // "包里那个"，不是系统里某个同名的旧版本）。
        const std::string hostDll = (std::filesystem::current_path() / "ShitScriptHost.dll").string();

        if (!std::filesystem::exists(hostDll)) {
            // 这是**硬失败**而不是"降级成无脚本"：包里写了 scriptAssembly 说明
            // 这个游戏就是靠 C# 脚本跑的，宿主缺失等于游戏没有逻辑。
            // 静默继续会得到"游戏启动了、画面在、但什么都不发生"—— 用户
            // 无法从这个现象推断出"导出包不完整"。
            ST_CORE_ERROR("找不到 C# 脚本宿主：{}", hostDll);
            ST_CORE_ERROR("该游戏包需要 C# 脚本才能运行，请重新导出"
                          "（导出时 SDK 里必须有 ShitScriptHost.dll）");
            Shit::Game::Destroy();
            pluginManager.UnloadAll();
            return 1;
        }

        const std::string asmAbs =
            (std::filesystem::path(scriptAssembly).is_absolute()
                 ? std::filesystem::path(scriptAssembly)
                 : std::filesystem::current_path() / scriptAssembly).string();

        if (!Shit::ScriptBridge::Get().Load(hostDll, asmAbs)) {
            const auto& err = Shit::ScriptBridge::Get().GetLastHostError();
            ST_CORE_ERROR("C# 脚本宿主加载失败：{}", err.empty() ? "(无详细原因)" : err);
            ST_CORE_ERROR("脚本程序集：{}", asmAbs);
            // 同上：写了 scriptAssembly 就是要跑脚本，起不来就是失败。
            Shit::Game::Destroy();
            pluginManager.UnloadAll();
            return 1;
        }
        ST_CORE_INFO("C# 脚本宿主已加载（{} 个类型）",
                     Shit::ScriptBridge::Get().GetRegisteredTypeNames().size());
    }

    const std::string scenePath = config.value("scene", "");
    if (!scenePath.empty()) {
        if (Shit::SceneManager::LoadSceneFromFile(scenePath)) {
            ST_CORE_INFO("已从 .scene 加载场景: {}", scenePath);
} else {
	            ST_CORE_ERROR("场景加载失败（{}），按空场景继续运行", scenePath);
	            loadEmptySceneFallback();
	        }
	    } else {
	        ST_CORE_WARN("config.json 未配置 scene 字段，启动空场景 + 默认相机");
	        loadEmptySceneFallback();
    }

    // 4. 主循环
    Shit::Game::Run();

    // 5. 清理：先销毁引擎，再卸载插件 DLL。
    // 顺序不可颠倒：场景内插件定义的 Behavior 组件在 Scene::destroy 里做虚调用
    //（vtable/RTTI 位于 DLL 内），先 FreeLibrary 会让析构访问已解除映射的代码（UAF 崩溃）
    Shit::Game::Destroy();

    // 5.5 托管宿主**必须在场景销毁之后**卸载（同上一条的理由，但方向相反）：
    // 场景里的 `ManagedComponent` 持有 `GCHandle`（指向 CLR 对象的强引用），
    // 而 `ScriptBridge::Unload()` 会清掉 `TypeRegistry` 里那批由宿主代码实现的
    // 委托（factory / 字段访问器）。先卸载宿主 → 组件析构时访问已卸载的
    // 托管宿主 → UAF。`Game::Destroy()` 已经销毁场景，这里才是安全点。
    if (Shit::ScriptBridge::Get().IsAvailable())
        Shit::ScriptBridge::Get().Unload();

    pluginManager.UnloadAll();

    return 0;
}
