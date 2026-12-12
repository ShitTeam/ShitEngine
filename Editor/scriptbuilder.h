#ifndef SCRIPTBUILDER_H
#define SCRIPTBUILDER_H

#include <QObject>
#include <QProcess>
#include <QStringList>

class QProcess;

/// P14 脚本工程编译器：封装 cmake configure + build（异步 QProcess 状态机）。
///
/// 用法：
///   builder->build(scriptsDir, buildDir, sdkDir, binDir);
/// 流程：configure（未配置或 SDK 变化）→ build → 检查 DLL 输出 → buildFinished。
/// 编译器随 SDK 自动探测：SDK 由 MSVC 构建 → VS 生成器；MinGW → Ninja+gcc/g++。
class ScriptBuilder : public QObject
{
    Q_OBJECT
public:
    explicit ScriptBuilder(QObject *parent = nullptr);
    ~ScriptBuilder();

    /// 是否正在构建（避免并发触发）
    bool isBuilding() const { return m_process != nullptr; }

    /// 启动一次构建（异步）。sdkDir 为空/不存在时失败并发出 buildFailed。
    void build(const QString &scriptsDir, const QString &buildDir,
               const QString &sdkDir, const QString &binDir);

    /// 探测引擎 SDK 编译器族（lib 目录下的导入库形态）
    enum class Toolchain { Unknown, MSVC, MinGW, Dotnet };
    static Toolchain detectToolchain(const QString &sdkDir);

    /// 探测本机是否有 dotnet 可执行（C# 脚本工程用，P35 / Phase 3.4）
    static bool hasDotnet();

    /// 构建一个 C# 脚本工程（P35 / Phase 3.4）
    ///
    /// 与 `build()` 的区别：C# 走 `dotnet build`，**没有 configure 阶段** ——
    /// 直接编译。刻意不复用 `build()` 的"configure → build"两段状态机：
    /// 伪造一个空的 configure 步会让状态机说谎（日志里出现"配置完成"而
    /// 实际什么都没配），而那正是调试构建问题时最误导人的东西。
    ///
    /// @param projectFile .csproj 绝对路径
    /// @param binDir 产物目录（程序集会被拷到这里，供引擎加载）
    /// @param scriptingDir 托管 SDK 目录（ShitEngine.Scripting.dll 所在）
    void buildCSharp(const QString &projectFile, const QString &binDir,
                     const QString &scriptingDir);

signals:
    /// 构建整体结束（success=重编译成功且 DLL 已产出/更新）
    void buildFinished(bool success);
    /// 构建提前失败（配置缺失/不可达），reason 供日志/弹窗
    void buildFailed(const QString &reason);
    /// cmake 原始输出（含进度与错误信息），供日志面板
    void buildOutput(const QString &line);

private slots:
    void onProcessFinished(int exitCode, QProcess::ExitStatus status);

private:
    void startConfigure();
    void startBuild();
    /// C# 构建：`dotnet build` 单步（无 configure 阶段）
    void startDotnetBuild();
    QStringList makeConfigureArgs() const;
    QStringList makeBuildArgs() const;
    QStringList makeDotnetArgs() const;
    /// 按 SDK bin/ 的引擎 DLL 形态选择插件构建配置：
    /// 只有 ShitEngine-d.dll → Debug；否则（仅 Release 或两者皆有）→ Release。
    /// Debug 插件与 Release 引擎 DLL 混用会因 _ITERATOR_DEBUG_LEVEL 不一致，
    /// 在 RegisterPluginTypes 跨 DLL 传 std::string 时崩溃。
    QString sdkBuildConfig() const;
    void finishSuccess();
    void finishFailure(const QString &reason);

    QProcess *m_process = nullptr;
    QString m_scriptsDir;
    QString m_buildDir;
    QString m_sdkDir;
    QString m_binDir;
    /// 本次构建是否为 C# 工程（决定 onProcessFinished 走哪条收尾逻辑）
    bool m_dotnetBuild = false;
    /// C# 工程文件与 SDK 目录（dotnet 构建用）
    QString m_dotnetProjectFile;
    QString m_dotnetScriptingDir;
    bool m_configured = false;   ///< 已成功 configure（本次会话内）
    bool m_lastConfigureFailed = false;  ///< configure 尝试过并失败（避免死循环）
    /// MSVC SDK 下的 VS 生成器候选（依次尝试，失败切换并清缓存重配）
    QStringList m_vsGenerators{ QStringLiteral("Visual Studio 17 2022"),
                                QStringLiteral("Visual Studio 18 2026") };
    int m_vsGeneratorIndex = 0;
    /// 上次配置成功的生成器下标（跨构建记忆：本机只装 VS18 时不必每次先试 VS17 失败一次）
    int m_lastGoodGeneratorIndex = 0;
};

#endif // SCRIPTBUILDER_H