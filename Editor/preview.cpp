#include "preview.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTemporaryFile>

#include "project.h"

#include <ShitEngine.h>
#include <ShitEngine/Core/EngineContext.h>
#include <ShitEngine/Core/Log.h>
#include <ShitEngine/Plugin/PluginManager.h>
#include <ShitEngine/Scene/SceneSerializer.h>
#include <ShitEngine/Scripting/ScriptBridge.h>

#include <nlohmann/json.hpp>

EnginePreview::EnginePreview(QObject *parent)
    : QObject(parent)
{
}

EnginePreview::~EnginePreview()
{
    stop();
}

bool EnginePreview::start()
{
    if (m_running) return true;

    m_context = std::make_unique<Shit::EngineContext>();
    Shit::EngineContext::setCurrent(m_context.get());

    Shit::Window::SetHidden(true); // 离屏渲染：隐藏窗口，渲染照常进行
    if (!Shit::Game::Init()) return false;

    // 引擎 spdlog → 编辑器日志面板（队列连接，兼容任意线程抵达）
    Shit::Log::SetMessageCallback([this](bool isCore, int level, const std::string &message) {
        emit engineLogMessage(isCore, level, QString::fromStdString(message));
    });

    // 加载插件（脚本库：注册自定义行为/组件类型 → 编辑器可实例化/序列化）。
    // 配置文件与 exe 同目录（与 Runtime 一致），缺失时忽略，不阻塞编辑器启动。
    m_plugins = std::make_unique<Shit::PluginManager>();
    const QString configPath = QCoreApplication::applicationDirPath() + "/config.json";
    if (QFile::exists(configPath)) {
        m_plugins->LoadFromConfig(configPath.toStdString());
        m_plugins->RegisterAllTypes();
    }

    // 构建共享场景：写临时 .scene 文件（仅编辑器相机 scene_camera），
    // 走 LoadSceneFromFile 统一加载路径（编辑/运行/切关三路合一）。
    // 游戏相机不定名（Unity 语义）：由 refreshCameras 从场景中挑选任意启用相机。
    QTemporaryFile tempSceneFile;
    tempSceneFile.setFileTemplate(QDir::tempPath() + "/preview_XXXXXX.scene");
    if (!tempSceneFile.open()) {
        ST_CORE_ERROR("[Preview] 无法创建临时场景文件");
        return false;
    }
    {
        const nlohmann::json previewScene = {
            {"version", 2},
            {"objects", {{
                {"name", "scene_camera"},
                {"parent", -1},
                {"data", {{
                    {"type", "TransformComponent"},
                    {"fields", nlohmann::json::object()}
                }, {
                    {"type", "CameraComponent"},
                    {"fields", {{"m_zoom", 1.0}}}
                }}}
            }}}
        };
        tempSceneFile.write(previewScene.dump(2).c_str());
    }
    tempSceneFile.close();  // 关闭后 LoadSceneFromFile 可读

    if (!Shit::SceneManager::LoadSceneFromFile(tempSceneFile.fileName().toStdString())) {
        ST_CORE_ERROR("[Preview] 初始场景加载失败");
        return false;
    }
    // QTemporaryFile 析构时自动删除临时文件

    m_scene = Shit::SceneManager::GetCurrentScene();
    refreshCameras();   // 按名定位编辑器/游戏相机

    m_logicalWidth = Shit::Renderer::GetLogicalWidth();
    m_logicalHeight = Shit::Renderer::GetLogicalHeight();
    m_pixels.resize(static_cast<size_t>(m_logicalWidth) * m_logicalHeight * 4);

    connect(&m_timer, &QTimer::timeout, this, &EnginePreview::tick);
    m_timer.start(1000 / 60);
    m_running = true;
    return true;
}

void EnginePreview::stop()
{
    if (!m_running) return;
    m_timer.stop();
    Shit::Log::SetMessageCallback(nullptr);   // 先解除日志转发（回调捕获 this，避免悬垂）
    if (m_context) {
        Shit::EngineContext::setCurrent(m_context.get());
        Shit::Game::SetIsRunning(false);   // 复位运行态标记，避免残留影响后续初始化
        // 先销毁引擎（场景内插件组件析构时的虚调用/RTTI 需要 DLL 仍驻留），
        // 再卸载插件——顺序颠倒会在组件析构时访问已解除映射的 vtable（UAF 崩溃）；
        // 与热重载路径（clearSceneObjects → 卸载）同一顺序原则
        Shit::Game::Destroy();
        if (m_plugins) m_plugins->UnloadAll();
        Shit::EngineContext::resetCurrent();
        m_context.reset();
    }
    m_scene = nullptr;
    m_editorCam = nullptr;
    m_gameCam = nullptr;
    m_running = false;
    // 引擎已整体销毁，宿主的类型注册随之失效（ScriptBridge 是进程级单例，
    // 但 TypeRegistry 属于刚销毁的那个 EngineContext）——本地状态必须同步清掉，
    // 否则下次 start() 后 m_managedActive 为真却指向一个空类型表。
    m_managedActive = false;
    m_managedAssemblyPath.clear();
}

Shit::Scene *EnginePreview::getScene()
{
    if (!m_context) return nullptr;
    Shit::EngineContext::setCurrent(m_context.get());
    return Shit::SceneManager::GetCurrentScene();
}

bool EnginePreview::loadProjectConfig(const QString &configPath)
{
    if (!m_running || !m_context) return false;
    Shit::EngineContext::setCurrent(m_context.get());

    clearSceneObjects();
    // 卸载前清理插件注册的系统（与 reloadProjectPlugins 的 2.5 段同款）：
    // Scene::m_systems 持有插件系统的裸指针（vtable 在 DLL 内），UnloadAll 释放
    // DLL 后下一 tick 的 m_systems[i]->update() 会虚调用进已释放模块（UAF 崩溃）
    {
        auto *scene = Shit::SceneManager::GetCurrentScene();
        if (scene) {
            for (const auto& name : scene->getRegisteredSystemTypeNames()) {
                const auto* ti = Shit::TypeRegistry::Get(name);
                if (ti && !ti->source.empty())
                    scene->unregisterSystem(name);
            }
            scene->flushPendingSystemRemovals();
        }
    }
    if (m_plugins) m_plugins->UnloadAll();
    m_plugins = std::make_unique<Shit::PluginManager>();

    if (!QFile::exists(configPath)) {
        ST_CORE_INFO("[Preview] 无插件配置文件（仅卸载旧插件）: {}", configPath.toStdString());
        return true;
    }
    m_plugins->LoadFromConfig(configPath.toStdString());
    m_plugins->RegisterAllTypes();

    // 加载失败（DLL 缺失/ABI 不匹配）→ 信号给 mainwindow 弹窗
    const auto &err = Shit::PluginManager::GetLastLoadError();
    if (!err.empty())
        emit pluginLoadFailed(QString::fromStdString(err));
    return true;
}

void EnginePreview::unloadPlugins()
{
    if (!m_running || !m_context) return;
    Shit::EngineContext::setCurrent(m_context.get());

    clearSceneObjects();
    // 卸载前清理插件注册的系统（与 reloadProjectPlugins 的 2.5 段同款，防 vtable 悬垂 UAF）
    {
        auto *scene = Shit::SceneManager::GetCurrentScene();
        if (scene) {
            for (const auto& name : scene->getRegisteredSystemTypeNames()) {
                const auto* ti = Shit::TypeRegistry::Get(name);
                if (ti && !ti->source.empty())
                    scene->unregisterSystem(name);
            }
            scene->flushPendingSystemRemovals();
        }
    }
    if (m_plugins) m_plugins->UnloadAll();
    m_plugins = std::make_unique<Shit::PluginManager>();
}

void EnginePreview::clearSceneObjects()
{
    auto *scene = Shit::SceneManager::GetCurrentScene();
    if (!scene) return;
    // 先收集再删（removeGameObject 当场 erase，不能边遍历边删）
    std::vector<Shit::GameObject *> all;
    for (auto &go : scene->getGameObjects()) {
        if (go->getName() != "scene_camera")
            all.push_back(go.get());
    }
    for (auto *go : all)
        scene->removeGameObject(go);
}

bool EnginePreview::reloadProjectPlugins(const QString &configPath,
                                         const std::function<bool()> &onDllReplaced)
{
    if (!m_running || !m_context) return false;
    Shit::EngineContext::setCurrent(m_context.get());

    auto *scene = Shit::SceneManager::GetCurrentScene();
    if (!scene) return false;

    // 1) 场景全量快照（含编辑器相机：恢复后编辑视点不丢）
    nlohmann::json snapshot;
    try {
        snapshot = Shit::SceneSerializer::toJson(scene);
    } catch (const std::exception &e) {
        ST_CORE_ERROR("[Preview] 热重载快照失败: {}", e.what());
        return false;
    }

    // 2) 销毁场景对象（组件析构调用旧 DLL 代码，必须在 FreeLibrary 前完成）
    clearSceneObjects();

    // 2.5) 卸载前清理插件注册的系统（防止 DLL 卸载后 vtable 悬垂）
    // 遍历场景系统，卸载所有 TypeInfo.source 非空（来自插件）的系统
    for (const auto& name : scene->getRegisteredSystemTypeNames()) {
        const auto* ti = Shit::TypeRegistry::Get(name);
        if (ti && !ti->source.empty()) {
            scene->unregisterSystem(name);
        }
    }
    // 立即处理待移除队列：确保系统在 DLL 卸载前被 destroy + 释放
    // （否则 fromJson 加载对象时组件 onAttach 会广播到 vtable 悬垂的系统 → 崩溃）
    scene->flushPendingSystemRemovals();

    // 3) 卸载旧插件 → 释放 DLL 文件锁
    if (m_plugins) m_plugins->UnloadAll();
    m_plugins = std::make_unique<Shit::PluginManager>();

    // 4) 文件替换回调（复制新 DLL 覆盖 bin/；此时旧 DLL 已无锁）
    if (onDllReplaced && !onDllReplaced()) {
        ST_CORE_ERROR("[Preview] 热重载：DLL 替换失败，已恢复原场景（未加载新插件）");
        try {
            Shit::SceneSerializer::fromJson(snapshot, scene);
        } catch (const std::exception &e) {
            ST_CORE_ERROR("[Preview] 热重载失败后场景恢复又失败: {}", e.what());
        }
        refreshCameras();
        return false;
    }

    // 5) 加载新 DLL + 注册反射类型
    if (!QFile::exists(configPath)) {
        ST_CORE_WARN("[Preview] 热重载：项目配置不存在，仅卸载插件: {}", configPath.toStdString());
        return true;
    }
    m_plugins->LoadFromConfig(configPath.toStdString());
    m_plugins->RegisterAllTypes();

    // 热重载路径同样报告加载失败（弹窗给用户，不再只进日志面板）
    const auto &err = Shit::PluginManager::GetLastLoadError();
    if (!err.empty())
        emit pluginLoadFailed(QString::fromStdString(err));

    // 6) 从快照恢复场景（相机兜底：快照内含相机，不会新增）
    try {
        Shit::SceneSerializer::fromJson(snapshot, scene);
    } catch (const std::exception &e) {
        ST_CORE_ERROR("[Preview] 热重载场景恢复失败: {}", e.what());
        return false;
    }

    refreshCameras();
    ST_CORE_INFO("[Preview] 热重载完成：插件已替换，场景已恢复（{} 个对象）", scene->getGameObjects().size());
    return true;
}

// ══════════════════════════════════════════════════════════════════════════
// C# 脚本宿主接入（阶段 3.5）
// ══════════════════════════════════════════════════════════════════════════

bool EnginePreview::loadManagedScripts(const QString &hostDllPath, const QString &assemblyPath)
{
    if (!m_running || !m_context) return false;
    Shit::EngineContext::setCurrent(m_context.get());

    // 脚本宿主是**可选**的：没有 .NET 运行时/没构建脚本程序集时，
    // 引擎与 C++ 插件照常工作。因此这里失败只记日志、返回 false，
    // 由调用方决定要不要提示用户（编辑器启动期不该弹窗打断）。
    const bool ok = Shit::ScriptBridge::Get().Load(
        hostDllPath.toStdString(), assemblyPath.toStdString());
    if (!ok) {
        const auto &err = Shit::ScriptBridge::Get().GetLastHostError();
        if (!err.empty())
            ST_CORE_WARN("[Preview] C# 脚本宿主未启用：{}", err);
        return false;
    }

    ST_CORE_INFO("[Preview] C# 脚本宿主已加载（{} 个类型）",
                 Shit::ScriptBridge::Get().GetRegisteredTypeNames().size());
    return true;
}

bool EnginePreview::hasManagedScripts() const
{
    return Shit::ScriptBridge::Get().IsAvailable();
}

bool EnginePreview::loadProjectManagedScripts(const Project &project)
{
    // 注意**不**在这里复位 `m_managedActive`：它表示"宿主已由本预览接入"，
    // 而宿主是进程级单例、加载后不会因为换项目而消失。切到非 C# 项目时它
    // 仍应保持为真（宿主确实还在），下面各成功路径各自显式赋值。
    m_managedLoadError.clear();

    if (!m_running || !m_context) {
        m_managedLoadError = QObject::tr("预览引擎未启动");
        return false;
    }
    Shit::EngineContext::setCurrent(m_context.get());

    // 判定"这个项目要不要托管脚本"用「声明是 C#」+「.csproj 确实在盘上」两条。
    // 缺任一都直接返回 true（**不是失败**）：C++ 项目走 PluginManager 那条路；
    // 声明 C# 但工程文件被手动删掉时也没有程序集可加载。
    // 与 Project::scriptAssemblyPath() 同一判据 —— 那边也是看磁盘上有什么，
    // 因为"声明与磁盘不一致"时按声明走会指向一个永远不存在的 DLL。
    if (project.scriptLanguage() != Project::ScriptLanguage::CSharp
        || !QFileInfo::exists(project.scriptProjectFile())) {
        // 刻意**不**卸载已加载的宿主：`ScriptBridge::Unload` 会 FreeLibrary，
        // 而这里无法自证"场景里已无 ManagedComponent"（那需要遍历场景）。
        // 留着宿主的代价只是 Add Component 菜单里多几个 C# 类型（点上去也真能用），
        // 而误卸载的代价是悬垂 GCHandle。两害相权，留着。
        if (m_managedActive)
            ST_CORE_INFO("[Preview] 当前项目不是 C# 脚本工程——托管宿主保持已加载状态");
        return true;
    }

    // ── 定位宿主 DLL：**先编辑器 exe 同目录**，再项目 SDK 的 bin/ ──
    //
    // **顺序不能反**：托管宿主用 `[DllImport("ShitEngine.dll")]` 调 `Shit_GetApi`
    // 取引擎 API 表，DllImport 按宿主程序集所在目录解析原生 DLL。若宿主来自
    // 项目 SDK 的 bin/（那份安装里还有**另一个** ShitEngine.dll），而正在运行的
    // Editor.exe 用的是自己目录下那份 ShitEngine.dll（开发树 `out/build/<配置>/bin/Editor.exe`
    // + 项目 SDK 指向另一次安装），进程里就会出现两个 ShitEngine.dll 模块：
    // 托管侧拿到的是另一个模块的 API 表，它的 EngineContext / 日志器从未初始化——
    // Bootstrap 仍成功、宿主照常注册类型，但 Input 恒 0、Time.DeltaTime 恒 0、
    // Scene.Find 永远无效、Debug.Log 静默消失（全是 `fn?.Invoke(...) ?? default`
    // 的静默回退）。真机 Editor E2E 实测过这条：两个 ShitEngine.dll 同时加载，
    // 表现是「C# 脚本在跑（探针文件写得出来）但读不到任何引擎状态」。
    // 因此优先用与当前 Editor 同目录（= 同一份 ShitEngine.dll）的宿主；
    // 仅当 exe 目录没有宿主时才回退到项目 SDK（如只装了 SDK 的情形）。
    QString hostDll;
    const QStringList hostCandidates = {
        QCoreApplication::applicationDirPath() + "/ShitScriptHost.dll",
        project.sdkDir().trimmed() + "/bin/ShitScriptHost.dll",
    };
    for (const QString &cand : hostCandidates) {
        if (!cand.isEmpty() && QFileInfo::exists(cand)) { hostDll = cand; break; }
    }

    // ── 定位脚本程序集：一律走 Project::scriptAssemblyPath() ──
    //
    // 不要在这里自己拼 bin/ 或复用 pluginDllPath()：C# 项目的 config.json
    // 刻意不写 plugins（那是 C++ 插件的列表），pluginDllPath() 对 C# 恒为空。
    const QString assembly = project.scriptAssemblyPath();
    if (assembly.isEmpty()) {
        m_managedLoadError = QObject::tr(
            "无法确定 C# 脚本程序集路径（项目 config.json 里没有 scriptAssembly，"
            "且 Scripts/ 下找不到 .csproj）");
        return false;
    }

    if (hostDll.isEmpty()) {
        // 宿主缺失是**最常见的失败**：SDK 没装全，或 CMake 没带 .NET 构建。
        // 报清楚"缺什么、在哪找过"，否则用户只看到脚本不跑而没有任何线索。
        m_managedLoadError = QObject::tr(
            "找不到 ShitScriptHost.dll。已查找：\n  %1\n  %2\n\n"
            "请重新执行 cmake --install 安装完整 SDK，"
            "或用带 .NET SDK 的配置构建一次引擎。")
            .arg(hostCandidates.at(0), hostCandidates.at(1));
        ST_CORE_ERROR("[Preview] C# 脚本宿主未加载：{}", m_managedLoadError.toStdString());
        return false;
    }

    // ── 程序集还没构建（全新项目）：**只加载宿主，不传程序集** ──
    //
    // 这不是失败。`Host_Reload` 对不存在的路径会明确返回 false（宿主侧
    // `ScriptTypeRegistry::Rebuild` 判 `File.Exists`），若把它当错误上报，
    // 用户刚建完项目打开就会看到一片红字 —— 而"还没构建过"是完全正常的初始态。
    //
    // 传空路径是**合法**状态（`ScriptBridge::Load` 的注释里写明）：
    // 宿主就绪、类型表为空。用户 Ctrl+B 之后 `reloadManagedScripts` 把真程序集
    // 接上即可，不需要重开项目。
    //
    // 这个判断必须**先于**下面的 IsAvailable() 分支：宿主是进程级单例，
    // 从项目 A 切到一个还没构建过脚本的项目 B 时它仍然就绪，走 reload 分支
    // 会拿一个不存在的路径去 ReloadWithSceneBarrier，然后报一个假的失败。
    if (!QFileInfo::exists(assembly)) {
        if (!Shit::ScriptBridge::Get().IsAvailable()
            && !loadManagedScripts(hostDll, QString())) {
            const auto &err = Shit::ScriptBridge::Get().GetLastHostError();
            m_managedLoadError = err.empty()
                ? QObject::tr("脚本宿主加载失败（无详细原因，详见日志面板）")
                : QString::fromStdString(err);
            return false;
        }
        m_managedActive = Shit::ScriptBridge::Get().IsAvailable();
        m_managedAssemblyPath.clear();   // 空 = 尚未构建
        ST_CORE_INFO("[Preview] C# 脚本宿主已就绪，程序集尚未构建（{}）——"
                     "构建后 Ctrl+B 自动接入", assembly.toStdString());
        return true;
    }

    // ── 宿主已就绪（进程级单例）：同一程序集直接复用，换项目则热重载 ──
    //
    // `ScriptBridge::Load` 是**幂等**的（已就绪时立刻返回 true），因为重复
    // boot CLR 会失败。所以"从 C# 项目 A 切到 C# 项目 B"时不能指望它换程序集：
    // 那样会静默沿用 A 的类型表，症状是 B 的 .scene 里托管组件全部消失。
    //
    // 判据用 `IsAvailable()` 而不是 `m_managedActive`：宿主是进程级单例，
    // 而 TypeRegistry 属于 EngineContext。引擎重建过（stop/start）之后宿主
    // 仍就绪、但类型表是空的 —— 那种情况下必须走一次 reload 才能把类型重新
    // 注册进**当前**这个 TypeRegistry。
    if (Shit::ScriptBridge::Get().IsAvailable()) {
        if (m_managedActive && m_managedAssemblyPath == assembly) {
            ST_CORE_INFO("[Preview] 托管脚本已就绪且程序集未变，复用（{}）", assembly.toStdString());
            return true;
        }
        ST_CORE_INFO("[Preview] 切换 C# 脚本程序集：{} → {}",
                     m_managedAssemblyPath.toStdString(), assembly.toStdString());
        // 此刻场景对象已被 `loadProjectConfig()` 清空（enterProject 的调用顺序
        // 保证），没有托管实例需要保留；ReloadWithSceneBarrier 的屏障照样正确。
        if (!reloadManagedScripts(assembly)) {
            const auto &err = Shit::ScriptBridge::Get().GetLastHostError();
            m_managedLoadError = err.empty()
                ? QObject::tr("切换脚本程序集失败（无详细原因，详见日志面板）")
                : QString::fromStdString(err);
            return false;
        }
        m_managedActive = true;
        m_managedAssemblyPath = assembly;
        return true;
    }

    if (!loadManagedScripts(hostDll, assembly)) {
        const auto &err = Shit::ScriptBridge::Get().GetLastHostError();
        m_managedLoadError = err.empty()
            ? QObject::tr("脚本宿主加载失败（无详细原因，详见日志面板）")
            : QString::fromStdString(err);
        return false;
    }

    m_managedActive = true;
    m_managedAssemblyPath = assembly;
    ST_CORE_INFO("[Preview] 项目托管脚本已接入：宿主 {}，程序集 {}",
                 hostDll.toStdString(), assembly.toStdString());
    return true;
}

bool EnginePreview::reloadManagedScripts(const QString &assemblyPath)
{
    if (!m_running || !m_context) return false;
    Shit::EngineContext::setCurrent(m_context.get());

    if (!Shit::ScriptBridge::Get().IsAvailable()) {
        ST_CORE_WARN("[Preview] 热重载 C# 脚本：宿主未加载，忽略");
        return false;
    }

    // 与 C++ 插件热重载**刻意不同**：这里**不**销毁场景对象。
    //
    // C++ 插件的屏障是"销毁对象"（vtable 在 DLL 里，FreeLibrary 后虚调用即 UAF）；
    // 托管脚本的 `ManagedComponent` 是引擎 DLL 里的真 C++ 对象，销毁它等于
    // 丢掉场景数据（对象位置、已改字段全没了）——那正是 3.5 验收要求**不能**
    // 发生的事。托管侧真正的屏障是 `GCHandle`：旧程序集卸载后它指向已解除
    // 映射的代码。所以只需释放托管实例，对象本身留着。
    //
    // `ReloadWithSceneBarrier` 就是这三步（释放实例 → 重载程序集 → 重建实例）
    // 的唯一正确编排，顺序写反即 UAF，因此不在这里手写。
    const bool ok = Shit::ScriptBridge::Get().ReloadWithSceneBarrier(assemblyPath.toStdString());
    if (!ok) {
        const auto &err = Shit::ScriptBridge::Get().GetLastHostError();
        ST_CORE_ERROR("[Preview] C# 脚本热重载失败：{}", err.empty() ? "(无详细原因)" : err);
        return false;
    }

    // 类型表变了 → 检查器/场景树的组件集合视图需要刷新，且选中态可能指向
    // 已重建的组件（UUID 不变，所以选中态仍然有效）。
    // 这里只需通知相机重定位（组件集合可能变化，例如脚本在 OnCreate 里建了对象）。
    refreshCameras();

    // 记下新程序集：Ctrl+B 也走这条路径，不更新的话"切项目时是否需要 reload"
    // 的判据会一直拿着旧路径，导致切回同一个程序集时多一次无谓热重载
    //（或更糟：以为已加载而实际上类型表是上一个项目的）。
    if (!assemblyPath.isEmpty()) m_managedAssemblyPath = assemblyPath;
    m_managedActive = true;

    ST_CORE_INFO("[Preview] C# 脚本热重载完成：场景对象与字段值保持不变");
    return true;
}

void EnginePreview::setPlaying(bool playing)
{
    if (!m_context) return;
    Shit::EngineContext::setCurrent(m_context.get());
    Shit::Game::SetPaused(!playing);
    // 播放 = 引擎运行态：Scene 增删走延时路径（与 Runtime 一致），
    // 游戏逻辑在迭代中删除对象安全；停止播放时复位回编辑态语义
    Shit::Game::SetIsRunning(playing);
}

void EnginePreview::refreshCameras()
{
    Shit::CameraComponent *prev = m_gameCam;   // 保存上一帧选择的游戏相机（清零前取，延续逻辑才生效）
    m_editorCam = nullptr;
    m_gameCam = nullptr;
    if (!m_scene) return;

    // 编辑器相机：约定名 scene_camera（场景视图基础设施，不入库/不参与游戏相机选择）
    for (auto &go : m_scene->getGameObjects()) {
        if (go->getName() == "scene_camera") {
            m_editorCam = go->getComponent<Shit::CameraComponent>();
            break;
        }
    }

    // 游戏相机：Unity 语义——场景里任何启用相机都行（不按名约定）。上一帧选中的
    // 用户相机若仍在场景则延续（避免 tick 双 pass 切换 enabled 造成选择抖动）；
    // 否则取 priority 最小的相机（与 RenderSystem 渲染顺序一致），无用户相机时
    // 兜底编辑器相机，保证运行视口画面不断流。
    // 注意：延续前必须先用指针比对做存活校验——prev 是跨帧缓存，播放中游戏逻辑
    // 销毁相机/切换场景（旧场景整体销毁）后它就是悬垂指针，直接 prev->getOwner()
    // 会解引用已释放内存（调试堆 0xDD 填充 → std::string::_Equal 读 0xffffffff
    // 访问违例，曾在此崩溃）。先遍历当前场景按指针比对确认存活，再解引用。
    bool prevAlive = false;
    if (prev && m_scene) {
        for (auto &go : m_scene->getGameObjects()) {
            if (go->getComponent<Shit::CameraComponent>() == prev) { prevAlive = true; break; }
        }
    }
    if (prevAlive && prev->getOwner()
            && prev->getOwner()->getName() != "scene_camera"
            && m_scene->containsGameObject(prev->getOwner())
            && prev->getOwner()->getComponent<Shit::CameraComponent>() == prev) {
        m_gameCam = prev;
        return;
    }

    Shit::CameraComponent *best = nullptr;
    for (auto &go : m_scene->getGameObjects()) {
        if (go->getName() == "scene_camera") continue;   // 编辑器相机不作为游戏相机
        auto *cam = go->getComponent<Shit::CameraComponent>();
        if (!cam) continue;
        if (!best || cam->getPriority() < best->getPriority())
            best = cam;
    }
    m_gameCam = best ? best : m_editorCam;
}

void EnginePreview::ensureCameras()
{
    if (!m_scene) return;
    // 只保证编辑器相机（scene_camera）存在：它是场景视图基础设施。
    // 游戏相机不定名，由 refreshCameras 从场景挑选（Unity 语义），缺失时
    // 兜底编辑器相机，无需补建任何游戏相机。
    if (!m_editorCam) {
        auto *go = m_scene->createGameObject("scene_camera");
        go->addComponent<Shit::TransformComponent>();
        m_editorCam = go->addComponent<Shit::CameraComponent>();
        if (m_editorCam) m_editorCam->setZoom(1.0f);
    }
}

void EnginePreview::tick()
{
    if (!m_context) return;
    Shit::EngineContext::setCurrent(m_context.get());

    // 单步：暂停态下临时解除暂停推进本帧，帧末恢复（游戏逻辑无感知）
    const bool stepping = m_stepRequested && Shit::Game::IsPaused();
    m_stepRequested = false;
    if (stepping) Shit::Game::SetPaused(false);

    // 场景指针每帧跟随 SceneManager：播放中游戏代码 LoadScene 会整体替换场景
    //（旧场景销毁），若仍持有旧指针，refreshCameras/渲染会解引用已释放内存。
    m_scene = Shit::SceneManager::GetCurrentScene();
    refreshCameras();   // 每帧重新定位（场景加载/编辑后相机可能重建，防悬空指针）
    if (!m_editorCam) {
        ensureCameras();        // 编辑器相机被（误）删/未建：自愈补齐，保证循环继续
        refreshCameras();
    }
    // 注意：不因相机缺失而提前 return——ensureCameras() 新建的对象当帧即入容器
    // （创建即属于场景，见 Scene::createGameObject），但下方各 pass 仍需要它存在才
    // 能出画面；缺失的相机由各 pass 的空守卫跳过、pass 后重新定位。

    Shit::Time::Update();
    Shit::EventBus::ProcessEvents();
    Shit::Input::Update();
    Shit::AudioPlayer::Update();

    // 游戏视图 pass：驱动逻辑一次（Behavior 等），渲染游戏相机 → target → 读图
    if (m_editorCam) m_editorCam->setEnabled(false);
    if (m_gameCam) m_gameCam->setEnabled(true);
    Shit::Renderer::BeginOffscreen();
    Shit::SceneManager::Update();
    // 播放中游戏逻辑可能 LoadScene 整体替换场景（旧场景销毁）——立即重取 m_scene，
    // 否则下方 refreshCameras/渲染会解引用已释放的 Scene（UAF）。
    m_scene = Shit::SceneManager::GetCurrentScene();
    // 游戏逻辑可能在 update 中创建/销毁相机 → 每个 pass 后重新定位，既让新建的
    // 相机立即可用，也防本帧缓存指针在 pass 间变成悬垂。
    refreshCameras();
    if (m_gameCam && Shit::Renderer::ReadPixels(m_pixels.data(), m_logicalWidth * 4)) {
        QImage image(m_pixels.data(), m_logicalWidth, m_logicalHeight,
                     m_logicalWidth * 4, QImage::Format_ARGB32);
        emit gameFrameReady(image.copy());
    }

    // 场景视图 pass：只渲染编辑器相机（不重跑逻辑），复用同一目标纹理。
    // 其余相机（游戏相机/分屏相机）渲染期间暂时禁用——否则它们的内容会叠加进
    // 编辑帧，多相机分屏时场景视图被各视口内容淹没（Unity 场景视图同样只看
    // 编辑器视角；游戏侧多相机 viewport 在运行视图 pass 照常全部渲染）。
    std::vector<std::pair<Shit::GameObject *, Shit::CameraComponent *>> userCams;
    if (m_scene) {
        for (auto &go : m_scene->getGameObjects()) {
            if (go->getName() == "scene_camera") continue;
            if (auto *cam = go->getComponent<Shit::CameraComponent>())
                userCams.emplace_back(go.get(), cam);
        }
    }
    if (m_editorCam) m_editorCam->setEnabled(true);
    for (auto &[owner, cam] : userCams) cam->setEnabled(false);
    if (m_scene) {
        if (auto *renderSystem = m_scene->getSystem<Shit::RenderSystem>())
            renderSystem->update();
    }
    // 恢复其余相机：渲染回调可能重入销毁对象。先以地址比对 owner 仍在场景再解引用，
    // 避免对已释放的 cam 调 getOwner()（悬垂 UAF）。
    for (auto &[owner, cam] : userCams) {
        if (!m_scene) break;
        if (m_scene->containsGameObject(owner)
            && owner->getComponent<Shit::CameraComponent>() == cam)
            cam->setEnabled(true);
    }
    // 渲染回调可能重入增删对象 → 发帧前再重新定位一次，避免把悬垂指针传给界面
    refreshCameras();
    if (m_editorCam && Shit::Renderer::ReadPixels(m_pixels.data(), m_logicalWidth * 4)) {
        QImage image(m_pixels.data(), m_logicalWidth, m_logicalHeight,
                     m_logicalWidth * 4, QImage::Format_ARGB32);
        emit sceneFrameReady(image.copy());
    }
    Shit::Renderer::EndOffscreen();

    // 收尾复位：编辑 pass 结束后把游戏相机恢复为启用。否则保存场景时若恰好
    // 处于禁用态（双 pass 竞态），会被序列化成禁用相机，下次加载触发引擎兜底。
    // 编辑器相机（scene_camera）不入库，无需复位。
    if (m_gameCam) m_gameCam->setEnabled(true);
    if (m_editorCam) m_editorCam->setEnabled(false);

    if (stepping) Shit::Game::SetPaused(true);   // 单步帧结束：恢复暂停
}
