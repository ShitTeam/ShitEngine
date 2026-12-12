#ifndef PREVIEW_H
#define PREVIEW_H

#include <QImage>
#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

namespace Shit { class EngineContext; class Scene; class CameraComponent; class PluginManager; }

class Project;

/// 引擎预览：单一 EngineContext + 单一场景，含编辑器相机（scene_camera 约定名）
/// 与游戏相机（任意名称，从场景启用相机中挑选，Unity 语义）。
/// 每帧两次渲染 pass（各只渲一个相机）→ 读回两个逻辑尺寸画面，分别供场景/运行视口。
/// 同一场景 ⇒ 编辑一处，两个视图同步反映。
/// 启动时从 exe 同目录 config.json 加载插件（脚本库），自定义行为类型可实例化/编辑/序列化。
class EnginePreview : public QObject
{
    Q_OBJECT
public:
    explicit EnginePreview(QObject *parent = nullptr);
    ~EnginePreview();

    /// 初始化预览引擎 + 加载插件 + 构建测试场景，启动定时渲染。成功返回 true。
    bool start();
    void stop();

    /// 预览的当前场景（共享，编辑器交互/场景树/序列化都用它）
    Shit::Scene *getScene();

    /// 预览引擎上下文（播放态输入转发需要 setCurrent）
    Shit::EngineContext *context() const { return m_context.get(); }

    /// 运行状态（start 后 true）
    bool isRunning() const { return m_running; }

    /// 切换项目插件集 —— 先清空场景对象（组件析构调用 DLL 内代码，须在
    /// UnloadAll 前完成），再卸载旧插件，最后从项目 config.json 加载新插件。
    /// configPath 不存在或没有 plugins 时仅完成卸载（不视为失败）。
    bool loadProjectConfig(const QString &configPath);

    /// 卸载项目插件（回到引擎内置类型集合）；场景对象先清空。
    void unloadPlugins();

    /// 热重载 —— 场景 JSON 快照 → 销毁场景对象（旧 DLL 代码析构完毕）
    /// → 卸载旧插件 →（可选 onDllReleased：此时旧 DLL 已无文件锁，可覆盖替换）
    /// → 从项目 config 重载新 DLL → 注册 → 快照恢复场景。
    /// 引擎会话与编辑器现场保持不变；onDllReleased 返回 false 则中止加载并恢复快照。
    /// 成功返回 true。
    bool reloadProjectPlugins(const QString &configPath,
                              const std::function<bool()> &onDllReplaced = {});

    /**
     * @brief C# 脚本热重载（阶段 3.5）—— 与 `reloadProjectPlugins` 同构，但屏障不同
     *
     * **为什么不能复用插件那条路**：C++ 插件热重载的屏障是"销毁场景对象"，
     * 因为组件的 vtable 在 DLL 里。托管脚本的屏障是"释放 `GCHandle`"：
     * `ManagedComponent` 是引擎 DLL 里的真 C++ 对象（**不能销毁**，销毁就丢
     * 场景数据了），但它持有指向 CLR 的强引用；旧程序集一卸载，那个
     * `GCHandle` 就指向已解除映射的代码 —— UAF。
     *
     * 所以顺序是：**保留场景对象**（位置/字段值全在引擎侧，天然不丢）
     * → 让每个 `ManagedComponent` 释放托管实例 → 卸载/重载程序集
     * → 重新建实例。`ScriptBridge::ReloadWithSceneBarrier` 已经把这三步
     * 封好了，这里只负责"当前上下文"与日志。
     *
     * @param assemblyPath 新脚本程序集路径；空 = 原地重载
     * @return 成功返回 true
     */
    bool reloadManagedScripts(const QString &assemblyPath = {});

    /// @brief C# 脚本是否可用（宿主已加载）
    bool hasManagedScripts() const;

    /// @brief 加载 C# 脚本宿主（项目为 C# 脚本工程时由 mainwindow 调）
    /// @param hostDllPath ShitScriptHost.dll 路径
    /// @param assemblyPath 脚本程序集路径
    bool loadManagedScripts(const QString &hostDllPath, const QString &assemblyPath);

    /**
     * @brief 按项目配置加载托管脚本宿主（编辑器打开项目时调用，Phase 3.5 收尾）
     *
     * 与 `loadProjectConfig()` 的分工：那个管 **C++ 插件**（`PluginManager`），
     * 这个管 **C# 程序集**（`ScriptBridge`）。两者刻意不合并成"加载项目脚本"——
     * 语言二选一，合并只会造出一个内部按语言分叉的函数。
     *
     * **必须在场景加载之前调用**（mainwindow 的 enterProject）：`.scene` 里的
     * 托管组件按类型名反查 `TypeRegistry`，宿主没加载时那个名字根本不存在，
     * 反序列化会把托管组件整块丢掉（且旧实现里连一条报错都没有）。
     *
     * 项目不是 C# 脚本工程（没有 `.csproj`）时直接返回 true —— 不是失败，
     * 只是没有托管脚本可加载（C++ 项目、纯场景项目都走这里）。
     *
     * 宿主 DLL 位置：优先 `<sdk>/bin/`（`cmake --install` 的布局），再退回
     * 编辑器 exe 同目录（开发树里 out/build/<配置>/bin/ 直接跑的情况）。
     *
     * @return 需要托管脚本且加载成功返回 true；无需托管脚本返回 true；
     *         需要但失败返回 false（调用方负责把原因摆到用户面前）
     */
    bool loadProjectManagedScripts(const Project &project);

    /// 最近一次 loadProjectManagedScripts 失败的原因（空 = 无失败；供 mainwindow 提示）
    QString lastManagedLoadError() const { return m_managedLoadError; }

    /// 当前是否已启用托管脚本（宿主就绪 + 至少注册成功过）
    bool isManagedScriptsActive() const { return m_managedActive; }

    /// 设置运行状态：true=引擎逻辑运行，false=暂停（画面静止）
    void setPlaying(bool playing);

    /// 单步：暂停态下请求推进一帧（下一 tick 临时解除暂停，帧末恢复暂停）
    void singleStep() { m_stepRequested = true; }

signals:
    /// 场景视图帧（编辑器相机，满窗）
    void sceneFrameReady(const QImage &image);
    /// 运行视图帧（游戏相机，居中）
    void gameFrameReady(const QImage &image);
    /// 引擎 spdlog 日志转发（isCore=引擎/用户日志；level=spdlog 等级；message=文本）
    void engineLogMessage(bool isCore, int level, const QString &message);
    /// 插件加载失败（DLL 缺失/ABI 不匹配等，detail 为引擎侧失败描述），
    /// 由 mainwindow 弹窗提示用户（延迟到事件循环空闲，避开启动期）
    void pluginLoadFailed(const QString &detail);

private slots:
    void tick();

private:
    /// 重新定位相机：编辑器相机按约定名 scene_camera；游戏相机取场景中
    /// priority 最小的非编辑器相机（上一帧选择仍在场景则延续），无则兜底编辑器相机
    void refreshCameras();
    /// 缺失的编辑器相机补齐（误删/播放中游戏逻辑销毁后自愈，保证场景视图不断流；
    /// 游戏相机不定名，无需补建，由 refreshCameras 挑选）
    void ensureCameras();
    /// 清空场景全部对象（保留编辑器相机 scene_camera；组件析构调用 DLL 代码）
    void clearSceneObjects();

    QTimer m_timer;
    std::unique_ptr<Shit::EngineContext> m_context;
    std::unique_ptr<Shit::PluginManager> m_plugins;   ///< 插件（脚本库）加载器
    Shit::Scene *m_scene = nullptr;            ///< 当前场景（SceneManager 持有）
    Shit::CameraComponent *m_editorCam = nullptr;
    Shit::CameraComponent *m_gameCam = nullptr;
    std::vector<uint8_t> m_pixels;
    int m_logicalWidth = 0;
    int m_logicalHeight = 0;
    bool m_running = false;
    bool m_stepRequested = false;   ///< 单步请求（Ctrl+Shift+P：暂停态推进一帧）

    // ── 托管脚本（C#）状态 ──
    /// 宿主是否已由本预览接入（= loadProjectManagedScripts 成功过）
    bool m_managedActive = false;
    /// 当前已加载的脚本程序集绝对路径（换项目时判断要不要热重载）
    QString m_managedAssemblyPath;
    /// 最近一次加载失败的原因（loadProjectManagedScripts 写，mainwindow 读去提示用户）
    QString m_managedLoadError;
};

#endif // PREVIEW_H