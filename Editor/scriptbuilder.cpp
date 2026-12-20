#include "scriptbuilder.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

ScriptBuilder::ScriptBuilder(QObject *parent)
    : QObject(parent)
{
}

ScriptBuilder::~ScriptBuilder()
{
    if (m_process) {
        m_process->disconnect(this);
        if (m_process->state() != QProcess::NotRunning)
            m_process->kill();
    }
}

ScriptBuilder::Toolchain ScriptBuilder::detectToolchain(const QString &sdkDir)
{
    QDir lib(sdkDir + "/lib");
    if (lib.exists()) {
        if (!lib.entryList({ QStringLiteral("ShitEngine*.lib") }, QDir::Files).isEmpty())
            return Toolchain::MSVC;
        if (!lib.entryList({ QStringLiteral("libShitEngine*.dll.a") }, QDir::Files).isEmpty())
            return Toolchain::MinGW;
    }
    return Toolchain::Unknown;
}

bool ScriptBuilder::hasDotnet()
{
    return !QStandardPaths::findExecutable(QStringLiteral("dotnet")).isEmpty();
}

// ══════════════════════════════════════════════════════════════════════════
// C# 脚本工程构建（P35 / Phase 3.4）
// ══════════════════════════════════════════════════════════════════════════

void ScriptBuilder::buildCSharp(const QString &projectFile, const QString &binDir,
                                const QString &scriptingDir)
{
    if (m_process) {
        emit buildFailed(tr("已有构建进行中"));
        return;
    }
    if (!QFileInfo::exists(projectFile)) {
        emit buildFailed(tr("C# 脚本工程不存在：%1").arg(projectFile));
        return;
    }
    if (!hasDotnet()) {
        // 明确说清"装什么、装完怎么验证"，而不是只报一句"找不到 dotnet"。
        // 这条提示是用户第一次接触 C# 脚本时最可能撞上的墙。
        emit buildFailed(tr("未找到 dotnet：请安装 .NET SDK 10.0 或更高版本，"
                            "并确认 `dotnet --version` 在命令行可用。"));
        return;
    }

    m_dotnetBuild = true;
    m_dotnetProjectFile = projectFile;
    m_dotnetScriptingDir = scriptingDir;
    m_scriptsDir = QFileInfo(projectFile).absolutePath();
    m_binDir = binDir;
    m_buildDir.clear();
    m_sdkDir.clear();
    m_configured = true;      // C# 没有 configure 阶段：直接视为已配置
    m_lastConfigureFailed = false;

    startDotnetBuild();
}

QStringList ScriptBuilder::makeDotnetArgs() const
{
    QStringList args;
    args << QStringLiteral("build") << m_dotnetProjectFile
         // Release 与引擎 SDK 的发布形态一致；Debug 会让脚本程序集依赖
         // 调试版运行时，而导出包带的是发布版。
         << QStringLiteral("-c") << QStringLiteral("Release")
         << QStringLiteral("--nologo");

    // 托管 SDK 目录：模板里已写了默认值，这里再显式传一次覆盖 ——
    // 用户换了 SDK 后 .csproj 里的旧路径不会自动更新，而命令行覆盖
    // 总是以「项目设置」当前值为准。
    if (!m_dotnetScriptingDir.isEmpty()) {
        QString dir = m_dotnetScriptingDir;
        dir.replace('\\', '/');
        // SDK 的托管目录约定名是 `lib/dotnet` —— 而 `dotnet build -p:ShitScriptingDir=.../dotnet`
        // 在 .NET SDK 10.0.301 上会把该属性值误判成第二个项目路径
        // （MSBUILD error MSB1008: 只能指定一个项目）。属性值补一个结尾 '/' 即可规避
        // （`.../dotnet/` 正常）。这是「编辑器里 Ctrl+B 永远构建失败、命令行手动
        // dotnet build 却成功」的根因（真机 Editor E2E 才发现：此前无自动化覆盖）。
        if (!dir.endsWith('/')) dir += '/';
        args << QStringLiteral("-p:ShitScriptingDir=%1").arg(dir);
    }
    return args;
}

void ScriptBuilder::startDotnetBuild()
{
    m_process = new QProcess(this);
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        const auto out = QString::fromLocal8Bit(m_process->readAllStandardOutput());
        if (!out.trimmed().isEmpty()) emit buildOutput(out.trimmed());
    });
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        const auto err = QString::fromLocal8Bit(m_process->readAllStandardError());
        if (!err.trimmed().isEmpty()) emit buildOutput(err.trimmed());
    });
    connect(m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, &ScriptBuilder::onProcessFinished);
    // 与 CMake 路径同样的 FailedToStart 处理：finished() 不会再发出，
    // 必须自行清理 m_process，否则后续构建永远报"已有构建进行中"。
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart) return;
        QProcess *p = m_process;
        m_process = nullptr;
        m_dotnetBuild = false;
        if (p) p->deleteLater();
        finishFailure(tr("无法启动 dotnet：未安装或不在 PATH 中"));
    });

    emit buildOutput(tr("── 构建 C# 脚本工程（%1）──").arg(QFileInfo(m_dotnetProjectFile).fileName()));
    m_process->start(QStringLiteral("dotnet"), makeDotnetArgs());
}

void ScriptBuilder::build(const QString &scriptsDir, const QString &buildDir,
                          const QString &sdkDir, const QString &binDir)
{
    if (m_process) {
        emit buildFailed(tr("已有构建进行中"));
        return;
    }
    m_scriptsDir = scriptsDir;
    m_buildDir = buildDir;
    m_sdkDir = sdkDir;
    m_binDir = binDir;
    m_configured = false;
    m_lastConfigureFailed = false;
    m_vsGeneratorIndex = m_lastGoodGeneratorIndex;   // 从上次成功生成器开始（避免每次先失败一次）

    if (!QFile::exists(scriptsDir + "/CMakeLists.txt")) {
        emit buildFailed(tr("脚本工程不存在：%1/CMakeLists.txt").arg(scriptsDir));
        return;
    }
    if (!QDir(sdkDir).exists()) {
        emit buildFailed(tr("引擎 SDK 目录无效：%1\n请通过「项目 → 项目设置…」配置 SDK。").arg(sdkDir));
        return;
    }
    if (detectToolchain(sdkDir) == Toolchain::Unknown) {
        emit buildFailed(tr("无法从 SDK 识别编译器（lib 目录下既无 ShitEngine*.lib 也无 libShitEngine*.dll.a）：%1").arg(sdkDir));
        return;
    }

    QDir().mkpath(buildDir);
    startConfigure();
}

QStringList ScriptBuilder::makeConfigureArgs() const
{
    QString sdk = m_sdkDir;
    sdk.replace('\\', '/');

    QStringList args;
    args << QStringLiteral("-S") << m_scriptsDir
         << QStringLiteral("-B") << m_buildDir
         << QStringLiteral("-DSHITENGINE_SDK_DIR=%1").arg(sdk);

    const Toolchain tc = detectToolchain(m_sdkDir);
    if (tc == Toolchain::MSVC) {
        args << QStringLiteral("-G") << m_vsGenerators.at(m_vsGeneratorIndex)
             << QStringLiteral("-A") << QStringLiteral("x64");
    } else {
        args << QStringLiteral("-G") << QStringLiteral("Ninja")
             << QStringLiteral("-DCMAKE_C_COMPILER=gcc")
             << QStringLiteral("-DCMAKE_CXX_COMPILER=g++")
             << QStringLiteral("-DCMAKE_BUILD_TYPE=%1").arg(sdkBuildConfig());
    }
    return args;
}

QStringList ScriptBuilder::makeBuildArgs() const
{
    QStringList args{ QStringLiteral("--build"), m_buildDir };
    if (detectToolchain(m_sdkDir) == Toolchain::MSVC)
        args << QStringLiteral("--config") << sdkBuildConfig();
    return args;
}

QString ScriptBuilder::sdkBuildConfig() const
{
    QDir bin(m_sdkDir + "/bin");
    const bool hasDebug = bin.exists(QStringLiteral("ShitEngine-d.dll"));
    const bool hasRelease = bin.exists(QStringLiteral("ShitEngine.dll"));
    if (hasDebug && !hasRelease)
        return QStringLiteral("Debug");
    return QStringLiteral("Release");
}

void ScriptBuilder::startConfigure()
{
    m_process = new QProcess(this);
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        const auto out = QString::fromLocal8Bit(m_process->readAllStandardOutput());
        if (!out.trimmed().isEmpty()) emit buildOutput(out.trimmed());
    });
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        const auto err = QString::fromLocal8Bit(m_process->readAllStandardError());
        if (!err.trimmed().isEmpty()) emit buildOutput(err.trimmed());
    });
    connect(m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, &ScriptBuilder::onProcessFinished);
    // cmake 无法启动（未安装/不在 PATH）→ 明确原因，否则只有含糊的退出码 -2。
    // 注意：FailedToStart 之后 finished() 不会再发出，必须在此自行清理 m_process，
    // 否则成员残留导致后续构建永远报“已有构建进行中”（直到重启编辑器）。
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart) return;
        QProcess *p = m_process;
        m_process = nullptr;
        if (p) p->deleteLater();
        if (!m_configured) m_lastConfigureFailed = true;
        finishFailure(tr("无法启动 cmake：未安装或不在 PATH 中"));
    });

    emit buildOutput(tr("── 配置脚本工程（%1）──").arg(QFileInfo(m_scriptsDir).fileName()));
    m_process->start(QStringLiteral("cmake"), makeConfigureArgs());
}

void ScriptBuilder::startBuild()
{
    // QProcess 复用：新进程对象
    m_process = new QProcess(this);
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        const auto out = QString::fromLocal8Bit(m_process->readAllStandardOutput());
        if (!out.trimmed().isEmpty()) emit buildOutput(out.trimmed());
    });
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        const auto err = QString::fromLocal8Bit(m_process->readAllStandardError());
        if (!err.trimmed().isEmpty()) emit buildOutput(err.trimmed());
    });
    connect(m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, &ScriptBuilder::onProcessFinished);
    // 同 startConfigure——FailedToStart 后 finished() 不再发出，须自行清理
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart) return;
        QProcess *p = m_process;
        m_process = nullptr;
        if (p) p->deleteLater();
        finishFailure(tr("无法启动 cmake：未安装或不在 PATH 中"));
    });

    emit buildOutput(tr("-- 编译脚本工程 --"));
    m_process->start(QStringLiteral("cmake"), makeBuildArgs());
}

void ScriptBuilder::onProcessFinished(int exitCode, QProcess::ExitStatus status)
{
    QProcess *p = m_process;
    const bool wasConfigure = !m_configured;
    m_process = nullptr;
    p->deleteLater();

    const bool ok = (status == QProcess::NormalExit && exitCode == 0);

    // ── C# 路径：单步构建，没有 configure/build 两段 ──
    if (m_dotnetBuild) {
        m_dotnetBuild = false;
        if (!ok) {
            finishFailure(tr("dotnet build 退出码 %1%2").arg(exitCode)
                .arg(status == QProcess::CrashExit ? tr("（进程异常退出）") : QString()));
            return;
        }
        finishSuccess();
        return;
    }

    if (wasConfigure) {
        m_configured = ok;
        m_lastConfigureFailed = !ok;
        if (ok) {
            m_lastGoodGeneratorIndex = m_vsGeneratorIndex;   // 记住本次成功生成器
            emit buildOutput(tr("-- 配置完成 --"));
            startBuild();
            return;
        }
        // MSVC 且还有 VS 生成器候选 → 切换重试（不同生成器的缓存需清空）
        if (m_vsGeneratorIndex + 1 < m_vsGenerators.size()) {
            ++m_vsGeneratorIndex;
            emit buildOutput(tr("-- VS 生成器 %1 不可用，改用 %2 --")
                .arg(m_vsGenerators.at(m_vsGeneratorIndex - 1), m_vsGenerators.at(m_vsGeneratorIndex)));
            QDir(m_buildDir).removeRecursively();
            startConfigure();
            return;
        }
    }
    if (!ok) {
        finishFailure(tr("cmake 退出码 %1%2").arg(exitCode)
            .arg(status == QProcess::CrashExit ? tr("（进程异常退出）") : QString()));
        return;
    }

    // build 成功 → 检查 DLL 是否已产出
    finishSuccess();
}

void ScriptBuilder::finishSuccess()
{
    if (m_binDir.isEmpty()) return; // defensive
    emit buildOutput(tr("-- 构建完成：产物目录 %1 --").arg(m_binDir));
    emit buildFinished(true);
}

void ScriptBuilder::finishFailure(const QString &reason)
{
    emit buildOutput(tr("** 构建失败：%1 **").arg(reason));
    emit buildFailed(reason);
}
