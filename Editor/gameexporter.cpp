#include "gameexporter.h"

#include "project.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>

#include <nlohmann/json.hpp>

namespace {

using json = nlohmann::json;

/// 复制单个文件到目标（自动建目录；目标已存在则先删后拷）
bool copyFile(const QString &src, const QString &dst, QString *err)
{
    if (!QFileInfo::exists(src)) {
        if (err) *err = QStringLiteral("源文件不存在：%1").arg(src);
        return false;
    }
    const QString dstAbs = QDir(dst).absolutePath();
    if (!QDir().mkpath(QFileInfo(dstAbs).absolutePath())) {
        if (err) *err = QStringLiteral("无法创建目录：%1").arg(QFileInfo(dstAbs).absolutePath());
        return false;
    }
    if (QFileInfo::exists(dstAbs)) QFile::remove(dstAbs);
    if (!QFile::copy(QFileInfo(src).absoluteFilePath(), dstAbs)) {
        if (err) *err = QStringLiteral("复制失败：%1 → %2").arg(src, dst);
        return false;
    }
    return true;
}

/// 递归复制目录（目标已存在时逐文件覆盖）
bool copyDirectory(const QString &srcDir, const QString &dstDir, QString *err)
{
    const QDir src(srcDir);
    if (!src.exists()) return true;   // 源目录不存在视为跳过

    if (!QDir().mkpath(dstDir)) {
        if (err) *err = QStringLiteral("无法创建目录：%1").arg(dstDir);
        return false;
    }
    for (const QFileInfo &info : src.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (info.isDir()) {
            if (!copyDirectory(info.absoluteFilePath(), dstDir + "/" + info.fileName(), err))
                return false;
        } else {
            if (!copyFile(info.absoluteFilePath(), dstDir + "/" + info.fileName(), err))
                return false;
        }
    }
    return true;
}

/// 一组文件的总体积（MB，向上取整）；用于导出日志给用户一个体积感知
qint64 dirSizeMb(const QStringList &files)
{
    qint64 bytes = 0;
    for (const QString &f : files) bytes += QFileInfo(f).size();
    return (bytes + 1024 * 1024 - 1) / (1024 * 1024);
}

/// SDK bin/ 中导出所需的运行库
struct SdkBinaries {
    QString runtimeExe;    ///< ShitRuntime.exe
    QString engineDll;     ///< ShitEngine.dll 或 ShitEngine-d.dll
    QStringList sdlDlls;   ///< 存在的 SDL3*.dll
    QString scriptHostDll; ///< ShitScriptHost.dll（C# 脚本宿主，可缺失）
    /// 宿主 boot 必需的托管文件（`ShitScriptHost.Managed.dll` + `.runtimeconfig.json`
    /// + `.deps.json`）。**必须与 scriptHostDll 同目录**，见 collectSdkBinaries 的说明。
    QStringList scriptHostManagedFiles;
};

/// 从 SDK bin/ 收集运行库；失败返回 false（err 说明缺失项）
bool collectSdkBinaries(const QString &sdkDir, SdkBinaries &out, QString *err)
{
    const QDir bin(sdkDir + "/bin");
    const QString runtime = bin.absoluteFilePath("ShitRuntime.exe");
    if (!QFileInfo::exists(runtime)) {
        if (err) *err = QStringLiteral("SDK 缺少 ShitRuntime.exe（请重新执行 cmake --install 更新 SDK）");
        return false;
    }
    out.runtimeExe = runtime;

    for (const QString &cand : { bin.absoluteFilePath("ShitEngine.dll"),
                                 bin.absoluteFilePath("ShitEngine-d.dll") }) {
        if (QFileInfo::exists(cand)) { out.engineDll = cand; break; }
    }
    if (out.engineDll.isEmpty()) {
        if (err) *err = QStringLiteral("SDK 缺少引擎 DLL（ShitEngine.dll / ShitEngine-d.dll）");
        return false;
    }

    for (const QString &name : { "SDL3.dll", "SDL3_image.dll", "SDL3_mixer.dll", "SDL3_ttf.dll" }) {
        const QString p = bin.absoluteFilePath(name);
        if (QFileInfo::exists(p)) out.sdlDlls << p;
    }

    // C# 脚本宿主（阶段 3.1）：**可选**。纯 C++ 项目不该因为没它就导出失败，
    // 而 C# 项目导出时会由下面 ensureDotnetPayload 显式校验（宁可那时明确失败，
    // 也不要产出一个"双击没反应"的包）。
    const QString host = bin.absoluteFilePath("ShitScriptHost.dll");
    if (QFileInfo::exists(host)) out.scriptHostDll = host;

    // ── 宿主 boot 必需的三个托管文件 ──────────────────────────────────────
    //
    // 原生 shim 按**自己所在目录**硬编码找这三个（见
    // `Scripting/src/ShitScriptHost.Native/src/ShitScriptHostNative.cpp`
    // 的 `moduleDirectory()` 与随后的 exists 检查）：
    //
    //     ShitScriptHost.Managed.dll                 ← 托管宿主程序集
    //     ShitScriptHost.Managed.runtimeconfig.json  ← hostfxr 用它决定框架版本
    //     ShitScriptHost.Managed.deps.json           ← hostfxr 用它解析依赖
    //
    // **只拷 .dll 是一个真实缺陷**（真机复现）：导出的包双击后
    // `ShitScriptHost` 报「找不到 runtimeconfig」→ 宿主起不来 → 所有 C# 脚本
    // 不跑，而引擎侧只看到一行「宿主未能启动」。`.deps.json` 更隐蔽：可能能
    // boot 但解析不到依赖。
    //
    // 这里只**收集**，是否必需由导出路径决定（C++ 项目不需要）——
    // 与 scriptHostDll 同样是"可缺失"，但 C# 分支会逐个校验，缺则明确失败。
    for (const QString &name : { "ShitScriptHost.Managed.dll",
                                 "ShitScriptHost.Managed.runtimeconfig.json",
                                 "ShitScriptHost.Managed.deps.json" }) {
        const QString p = bin.absoluteFilePath(name);
        if (QFileInfo::exists(p)) out.scriptHostManagedFiles << p;
    }

    return true;
}

/// 一个 C# 脚本工程的导出载荷：装配包需要的全部文件
struct DotnetPayload {
    QString      assembly;      ///< 脚本程序集（.dll）
    QStringList  managedFiles;  ///< 程序集 + 依赖 + .runtimeconfig.json + .deps.json
    QStringList  runtimeFiles;  ///< CoreCLR 运行时文件（hostfxr / coreclr / System.*.dll …）
    QString      dotnetRoot;    ///< 检测到的 .NET 根目录
};

/// 托管 SDK（`ShitEngine.Scripting.dll`）的候选目录，顺序即优先级
///
/// 抽成独立函数是因为**报错信息也要用同一份列表**：候选路径在实现里和错误文案
/// 里各写一遍的话，改路径时必然只改一处，于是出现"报错说查过 X，实际查的是 Y"
/// —— 那正是本文件反复在避免的误导性错误信息。
QStringList scriptingSdkCandidates(const Project &project)
{
    return {
        project.sdkDir() + "/lib/dotnet",                   // 官方位置（cmake --install）
        project.sdkDir() + "/bin/dotnet",                   // 旧布局兜底
        QCoreApplication::applicationDirPath() + "/dotnet", // 编辑器旁的调试布局
    };
}

/// 托管 SDK 目录（`ShitEngine.Scripting.dll` 所在）
///
/// 三个候选都没有时返回**空串**——调用方必须把它当成"导出不可能成功"处理
/// （`collectDotnetPayload` 里就是这么做的：空返回值直接给出明确失败信息，
/// 而不是让导出一个缺托管程序集、运行时才报错的包）。
QString scriptingSdkDir(const Project &project)
{
    // SDK 的 `cmake --install` 会把托管 SDK 放在 <sdk>/lib/dotnet/ 下（见
    // Engine/CMakeLists.txt 的 install 段）。这里按同一约定解析，而**不从
    // 项目配置里另存一份路径** —— 两份路径早晚会不同步（换 SDK 后一份更新、
    // 一份没更新），而"导出时结果错"是最难查的一类问题。
    for (const QString &c : scriptingSdkCandidates(project)) {
        if (QFileInfo::exists(c + "/ShitEngine.Scripting.dll")) return c;
    }
    return {};
}

/// 探测本机 .NET 运行时根目录（`dotnet --info` 的解析重量级，这里用稳健的
/// 环境变量 + 常见安装位置）。
QString detectDotnetRoot()
{
    // 1) 环境变量（官方推荐，dotnet 自身也认它）
    const QString envRoot = qEnvironmentVariable("DOTNET_ROOT");
    if (!envRoot.isEmpty() && QFileInfo::exists(envRoot + "/shared/Microsoft.NETCore.App"))
        return QDir::cleanPath(envRoot);

    // 2) `dotnet` 可执行所在目录的上一级（C:\Program Files\dotnet）
    const QString dotnet = QStandardPaths::findExecutable("dotnet");
    if (!dotnet.isEmpty()) {
        const QDir bin = QFileInfo(dotnet).absoluteDir();
        const QString root = bin.absolutePath();
        if (QFileInfo::exists(root + "/shared/Microsoft.NETCore.App")) return root;
    }

    // 3) Windows 默认安装位置兜底
#ifdef Q_OS_WIN
    for (const QString &cand : { QStringLiteral("C:/Program Files/dotnet"),
                                 QStringLiteral("C:/Program Files (x86)/dotnet") }) {
        if (QFileInfo::exists(cand + "/shared/Microsoft.NETCore.App")) return cand;
    }
#endif
    return {};
}

/// 收集 .NET 导出载荷；失败时 err 说明缺什么、怎么修
bool collectDotnetPayload(const Project &project, DotnetPayload &out, QString *err)
{
    // 脚本程序集：按脚本语言分派解析（`scriptAssemblyPath()`），**不是**
    // `pluginDllPath()`。
    //
    // 为什么这两者不能混：`pluginDllPath()` 读的是 `config.json` 的 `plugins`
    // 数组，而 C# 项目按设计**刻意不写 `plugins`**（那是 C++ 插件的加载列表，
    // 塞进托管程序集会让 `PluginManager` 报缺导出函数，见下方 config.json
    // 生成处的说明）。于是 `pluginDllPath()` 对 C# 项目恒返回空串 —— 用它找
    // 托管程序集的导出**永远失败**，而且报的是"未构建"，把「路径解析错了」
    // 伪装成「你没构建」，把用户往错的方向推。
    const QString assembly = project.scriptAssemblyPath();

    // 两种失败必须分开报，因为修法完全不同：
    //   ① 路径为空  → 配置问题（磁盘上没有 .csproj，config 里也没有插件）
    //   ② 路径非空但文件不存在 → 构建问题（按 Ctrl+B 即可）
    // 合并成一条"未构建"是此前误导用户的根源。
    if (assembly.isEmpty()) {
        if (err) {
            *err = QStringLiteral(
                "项目配置里找不到脚本程序集：Scripts/ 下没有 %1.csproj，"
                "config.json 的 plugins 数组也没有配置插件 DLL。\n"
                "请确认项目带脚本工程（项目设置 → 通用），或重新生成脚本工程模板。")
                .arg(project.scriptTargetName());
        }
        return false;
    }
    if (!QFileInfo::exists(assembly)) {
        if (err) {
            *err = QStringLiteral(
                "C# 脚本程序集未构建（%1）——请在编辑器按 Ctrl+B 构建脚本后再导出")
                .arg(assembly);
        }
        return false;
    }
    out.assembly = assembly;
    const QString asmDir = QFileInfo(assembly).absolutePath();

    // 程序集 + 同目录的全部 .dll/.json（依赖、runtimeconfig、deps.json）
    // 为什么整目录收而不是只收程序集本身：.NET 的 `hostfxr` 靠 `.deps.json`
    // 解析依赖，靠 `.runtimeconfig.json` 决定框架版本。少一个文件
    // 宿主就起不来，而症状是"双击后进程立刻退出"，没有任何提示 ——
    // 这正是 phase 3.1 里反复强调过的那类"静默失败"。
    const QDir dir(asmDir);
    for (const QFileInfo &info : dir.entryInfoList(QDir::Files)) {
        const QString suffix = info.suffix().toLower();
        if (suffix == QStringLiteral("dll") || suffix == QStringLiteral("json"))
            out.managedFiles << info.absoluteFilePath();
    }
    // 程序集旁若有 ShitEngine.Scripting.dll（托管 SDK），必须在包内 ——
    // 引擎不随包提供它（它是 API 面，不是运行时依赖），而脚本程序集引用它。
    //
    // **为什么还要回退到 SDK 目录去找**：脚本工程模板用
    // `<Private>false</Private>` 引用托管 SDK（见 templates/scripts/ShitScripts.csproj.in），
    // 那是刻意的 —— 不让每个用户工程都把 SDK 拷进自己的 bin/。代价是
    // `dotnet build` 的输出目录里**根本没有** ShitEngine.Scripting.dll，
    // 只查程序集同目录会得到一个"看起来成功、双击后宿主起不来"的包
    //（宿主程序集依赖它，CoreCLR 按宿主所在目录解析依赖，缺了就是静默失败）。
    // 所以第二个来源是 SDK 里的托管程序集目录。
    const QString scriptingDll = asmDir + "/ShitEngine.Scripting.dll";
    if (QFileInfo::exists(scriptingDll)) {
        if (!out.managedFiles.contains(scriptingDll)) out.managedFiles << scriptingDll;
    } else {
        const QString sdkScriptingDir = scriptingSdkDir(project);
        if (sdkScriptingDir.isEmpty()) {
            // 三个候选都没有 → 导出的包必然缺托管 SDK（见上面那段），
            // 明确失败而不是产出一个跑不起来的包。错误信息把**实际查过的
            // 三个路径**列出来：否则用户只能猜"SDK 目录是不是配错了"。
            if (err) {
                *err = QStringLiteral(
                    "找不到托管 SDK（ShitEngine.Scripting.dll）——脚本程序集引用了它，"
                    "导出的包缺它会在启动时静默失败。\n"
                    "已查找：\n  %1\n"
                    "请重新执行 cmake --install 安装完整 SDK（会把托管 SDK 装到 "
                    "<SDK>/lib/dotnet/），或在项目设置里指向正确的引擎 SDK 目录。")
                    .arg(scriptingSdkCandidates(project).join(QStringLiteral("\n  ")));
            }
            return false;
        }
        out.managedFiles << QDir::cleanPath(sdkScriptingDir + "/ShitEngine.Scripting.dll");
    }

    // ── .NET 运行时 ──
    out.dotnetRoot = detectDotnetRoot();
    if (out.dotnetRoot.isEmpty()) {
        if (err) {
            *err = QStringLiteral(
                "未检测到 .NET 运行时（DOTNET_ROOT 未设置，且常见安装位置都没有 shared/Microsoft.NETCore.App）。\n"
                "C# 脚本导出的游戏包需要 .NET 运行时：请安装 .NET Desktop Runtime 10.x，"
                "或改用「框架依赖」模式让玩家自行安装。");
        }
        return false;
    }

    // 运行时文件：hostfxr + 目标框架的整个目录（coreclr / System.*.dll / 等）。
    // 只收 Microsoft.NETCore.App（控制台运行时）—— 我们不用 WPF/WinForms，
    // 收 WindowsDesktop 会把包白胖一倍。
    const QString sharedRoot = out.dotnetRoot + "/shared/Microsoft.NETCore.App";
    const QDir shared(sharedRoot);
    const QStringList versions =
        shared.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    if (versions.isEmpty()) {
        if (err) *err = QStringLiteral(".NET 运行时目录为空：%1").arg(sharedRoot);
        return false;
    }
    // 取最高版本（目录名按字典序倒排，10.0.9 > 6.0.21 的字典序成立；
    // 真要严谨排序应解析版本号，但这里候选只有个位数且主版本不会到两位数之后）
    const QString runtimeDir = sharedRoot + "/" + versions.first();
    const QDir rt(runtimeDir);
    for (const QFileInfo &info : rt.entryInfoList(QDir::Files))
        out.runtimeFiles << info.absoluteFilePath();

    // hostfxr.dll：由 host 目录提供（不在 shared/ 里），宿主 boot 需要它
    const QString hostfxrDir = out.dotnetRoot + "/host/fxr";
    const QDir fxr(hostfxrDir);
    const QStringList fxrVersions =
        fxr.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    if (fxrVersions.isEmpty()) {
        if (err) *err = QStringLiteral("未找到 hostfxr：%1").arg(hostfxrDir);
        return false;
    }
    for (const QFileInfo &info : QFileInfo(hostfxrDir + "/" + fxrVersions.first()).dir()
                                   .entryInfoList(QDir::Files)) {
        if (info.fileName().startsWith(QStringLiteral("hostfxr"), Qt::CaseInsensitive) ||
            info.fileName().startsWith(QStringLiteral("hostpolicy"), Qt::CaseInsensitive)) {
            out.runtimeFiles << info.absoluteFilePath();
        }
    }

    return true;
}

/// 字符串字段的路径归类：不动 / 绝对路径且存在 / 项目根内相对路径且存在
enum class Resolved { NotResource, AbsoluteExisting, RelativeExisting };

Resolved classifyPath(const QString &value, const QString &projectRoot)
{
    if (value.isEmpty() || value.contains('\n')) return Resolved::NotResource;
    if (QDir::isAbsolutePath(value))
        return QFileInfo::exists(value) ? Resolved::AbsoluteExisting : Resolved::NotResource;
    return QFileInfo::exists(QDir(projectRoot).absoluteFilePath(value))
        ? Resolved::RelativeExisting : Resolved::NotResource;
}

/// 深度改写 JSON 中的字符串字段（资源路径）：
///  - 项目根内存在的相对路径 → 复制到导出包同相对位置，字段保持原值（运行时相对 exe 目录命中）
///  - 存在的绝对路径 → 复制到导出包 Assets/（已存在则跳过，避免覆盖 Assets 同名字体的同名文件），
///    字段改写为 "Assets/<basename>"
/// 不存在的字符串（名称、任意文本）保持原样。conflicts 收集同名冲突提示。
void rewriteResourcePaths(json &node, const QString &projectRoot, const QString &outDir,
                          QStringList *conflicts)
{
    if (node.is_string()) {
        const QString value = QString::fromStdString(node.get<std::string>());
        switch (classifyPath(value, projectRoot)) {
            case Resolved::NotResource:
                return;
            case Resolved::AbsoluteExisting: {
                const QString dst = QStringLiteral("Assets/%1").arg(QFileInfo(value).fileName());
                const QString dstAbs = outDir + "/" + dst;
                const bool alreadyThere = QFileInfo::exists(dstAbs);
                if (alreadyThere) {
                    if (conflicts && QFileInfo(dstAbs).absoluteFilePath() != QFileInfo(value).absoluteFilePath())
                        conflicts->append(QStringLiteral("资源随 Assets 目录已入包，引用统一为 %1（原绝对路径 %2 不再使用）")
                                          .arg(dst, QFileInfo(value).absoluteFilePath()));
                } else {
                    QDir().mkpath(QFileInfo(dstAbs).absolutePath());
                    if (QFile::copy(QFileInfo(value).absoluteFilePath(), dstAbs) && conflicts)
                        conflicts->append(QStringLiteral("已随导出复制：%1").arg(QFileInfo(value).absoluteFilePath()));
                }
                node = dst.toStdString();
                return;
            }
            case Resolved::RelativeExisting: {
                const QString cleaned = QDir::cleanPath(value);
                const QString abs = QDir(projectRoot).absoluteFilePath(value);
                if (cleaned == ".." || cleaned.startsWith("../")) {
                    // 相对路径逃逸项目根（如 ../xxx.png）：按绝对路径分支处理——
                    // 直接按原值复制会写进"导出包之外"（且运行时相对 exe 目录同样落空），
                    // 收进包内 Assets/ 并改写字段，保证产物自包含
                    const QString src = QFileInfo(abs).absoluteFilePath();
                    const QString dst = QStringLiteral("Assets/%1").arg(QFileInfo(src).fileName());
                    const QString dstAbs = outDir + "/" + dst;
                    if (!QFileInfo::exists(dstAbs)) {
                        QDir().mkpath(QFileInfo(dstAbs).absolutePath());
                        QFile::copy(src, dstAbs);
                    }
                    node = dst.toStdString();
                    return;
                }
                const QString dstAbs = outDir + "/" + value;
                if (QFileInfo(abs).isFile() && !QFileInfo::exists(dstAbs)) {
                    QDir().mkpath(QFileInfo(dstAbs).absolutePath());
                    QFile::copy(abs, dstAbs);
                }
                return;   // 保持原样
            }
        }
        return;
    }
    if (node.is_object()) {
        for (auto it = node.begin(); it != node.end(); ++it)
            rewriteResourcePaths(it.value(), projectRoot, outDir, conflicts);
    } else if (node.is_array()) {
        for (auto &item : node)
            rewriteResourcePaths(item, projectRoot, outDir, conflicts);
    }
}

} // namespace

bool exportGame(const Project &project, const GameExportOptions &options,
                const std::function<void(const QString &)> &log, QString *err)
{
    const auto info = [&log](const QString &msg) { if (log) log(msg); };

    // 1. 前置校验
    const QString sdkDir = project.sdkDir();
    if (sdkDir.trimmed().isEmpty() || !QDir(sdkDir).exists()) {
        if (err) *err = QStringLiteral("项目未配置有效的引擎 SDK 目录（文件 → 项目设置… → 通用 → 引擎 SDK 目录）。");
        return false;
    }
    if (options.outDir.trimmed().isEmpty()) {
        if (err) *err = QStringLiteral("未选择输出目录。");
        return false;
    }
    if (options.gameName.trimmed().isEmpty()) {
        if (err) *err = QStringLiteral("未填写游戏名。");
        return false;
    }
    if (!QFileInfo::exists(options.scenePath)) {
        if (err) *err = QStringLiteral("起始场景不存在：%1").arg(options.scenePath);
        return false;
    }

    const QString outDir = QDir::cleanPath(options.outDir);
    const QString gameName = options.gameName.trimmed();

    // 2. 从 SDK 收集运行库
    SdkBinaries sdk;
    {
        QString sdkErr;
        if (!collectSdkBinaries(sdkDir, sdk, &sdkErr)) {
            if (err) *err = sdkErr;
            return false;
        }
    }

    if (!QDir().mkpath(outDir)) {
        if (err) *err = QStringLiteral("无法创建输出目录：%1").arg(outDir);
        return false;
    }

    info(QStringLiteral("── 导出游戏：%1 → %2 ──").arg(gameName, outDir));

    // 3. 运行库：exe（改名）+ 引擎 DLL + SDL 全家
    {
        const QString exeName = gameName + QStringLiteral(".exe");
        if (!copyFile(sdk.runtimeExe, outDir + "/" + exeName, err)) return false;
        info(QStringLiteral("✓ %1（运行时 ShitRuntime.exe）").arg(exeName));

        if (!copyFile(sdk.engineDll, outDir + "/" + QFileInfo(sdk.engineDll).fileName(), err)) return false;
        info(QStringLiteral("✓ %1").arg(QFileInfo(sdk.engineDll).fileName()));
        for (const QString &dll : sdk.sdlDlls) {
            if (!copyFile(dll, outDir + "/" + QFileInfo(dll).fileName(), err)) return false;
            info(QStringLiteral("✓ %1").arg(QFileInfo(dll).fileName()));
        }
        if (sdk.sdlDlls.size() < 4) {
            // SDK 运行库不全 → 直接失败（此前仅 ⚠ 提示却返回成功，
            // 产出的包运行时会缺子系统崩溃，用户拿到"导出完成"的假象）
            if (err)
                *err = QStringLiteral("SDK 缺少部分 SDL 动态库（%1/4）——请重新安装完整 SDK（cmake --install）").arg(sdk.sdlDlls.size());
            return false;
        }
    }

    // 4. 项目脚本（C++ 插件 DLL / C# 程序集 + .NET 运行时）
    //
    // 两条路**互斥**：一个项目要么是 C++ 脚本工程（CMakeLists.txt + 插件 DLL），
    // 要么是 C# 脚本工程（.csproj + 程序集）。同时导出两者的产物没有意义
    // （PluginManager 会把 C# 程序集当 C++ 插件加载 → 找不到导出函数 → 报错）。
    // 判定用"磁盘上实际有什么"，不用 config 里的声明：声明可能与实际不同步。
    //
    // **这个判据必须与 `Project::scriptAssemblyPath()` 内部那条一模一样**：
    // 两者都只看 `Scripts/<Name>Scripts.csproj` 是否存在。若这里判 true 而
    // 那边走 C++ 分支（或反之），导出就会把插件 DLL 当托管程序集塞进包
    //（config.json 写 scriptAssembly、缺 plugins → Runtime 加载不到脚本，
    // 且不报错）。改其中一处时必须同时改另一处。
    const QString pluginDll = project.pluginDllPath();
    const bool isManagedProject =
        QFileInfo::exists(project.scriptsDir() + "/" + project.scriptTargetName() + ".csproj");

    DotnetPayload dotnet;
    const bool havePluginDll = !pluginDll.isEmpty() && QFileInfo::exists(pluginDll);

    if (isManagedProject) {
        QString dnErr;
        if (!collectDotnetPayload(project, dotnet, &dnErr)) {
            if (err) *err = dnErr;
            return false;
        }

        // 4a. 脚本程序集 + 依赖 + runtimeconfig/deps.json（平铺进包根目录）
        const QString asmName = QFileInfo(dotnet.assembly).fileName();
        for (const QString &f : dotnet.managedFiles) {
            if (!copyFile(f, outDir + "/" + QFileInfo(f).fileName(), err)) return false;
        }
        info(QStringLiteral("✓ %1（C# 脚本程序集，含 %2 个依赖文件）")
             .arg(asmName).arg(dotnet.managedFiles.size() - 1));

        // 4b. C# 脚本宿主 DLL（引擎按 LoadLibrary 加载它，必须与 exe 同目录）
        if (sdk.scriptHostDll.isEmpty()) {
            // SDK 里没有宿主 → 导出的包双击后会"什么都没发生"（脚本不运行但也不报错）。
            // 明确失败并给出修法，而不是产出一个假成功的包。
            if (err)
                *err = QStringLiteral(
                    "SDK 缺少 ShitScriptHost.dll —— 请重新执行 cmake --install 安装完整 SDK。\n"
                    "（C# 脚本项目导出的游戏包必须带脚本宿主，否则脚本不会运行）");
            return false;
        }
        if (!copyFile(sdk.scriptHostDll, outDir + "/" + QFileInfo(sdk.scriptHostDll).fileName(), err))
            return false;
        info(QStringLiteral("✓ %1（C# 脚本宿主）").arg(QFileInfo(sdk.scriptHostDll).fileName()));

        // 4b-2. 宿主 boot 必需的托管文件（详见 collectSdkBinaries 里的说明）
        //
        // 三个文件必须与 `ShitScriptHost.dll` **同目录**：原生 shim 用
        // `moduleDirectory()`（它自己的 LoadLibrary 路径）拼出这两个 json 的
        // 路径，没有任何搜索策略会去别处找。放错目录 = 宿主起不来。
        //
        // 缺任何一个都是**硬失败**：产出一个"双击后进程立刻退出"的包，
        // 比导出时明确报错糟得多 —— 用户会以为是自己机器的问题。
        // （真机复现过：只拷 .dll 时宿主报「找不到 runtimeconfig」。）
        for (const QString &need : { QStringLiteral("ShitScriptHost.Managed.dll"),
                                     QStringLiteral("ShitScriptHost.Managed.runtimeconfig.json"),
                                     QStringLiteral("ShitScriptHost.Managed.deps.json") }) {
            const QString src = QFileInfo(sdk.scriptHostDll).absolutePath() + "/" + need;
            bool found = false;
            for (const QString &f : sdk.scriptHostManagedFiles) {
                if (QFileInfo(f).fileName() == need) { found = true; break; }
            }
            if (!found || !QFileInfo::exists(src)) {
                if (err)
                    *err = QStringLiteral(
                        "SDK 缺少 C# 宿主文件 %1 —— 请重新执行 cmake --install 安装完整 SDK。\n"
                        "（脚本宿主启动时需要它；缺了导出的游戏会双击后立刻退出）").arg(need);
                return false;
            }
            if (!copyFile(src, outDir + "/" + need, err)) return false;
        }
        info(QStringLiteral("✓ C# 宿主托管文件（%1 个：程序集 + runtimeconfig + deps.json）")
             .arg(sdk.scriptHostManagedFiles.size()));

        // 4b-3. nethost.dll —— `ShitScriptHost.dll` 的**直接依赖**
        //
        // 真机复现过：漏了它，`LoadLibrary` 返回 126（ERROR_MOD_NOT_FOUND），
        // 引擎侧只看到「加载脚本宿主失败」，完全看不出是缺哪个 DLL。
        // 126 是 Windows 最容易误判的错误码之一 —— 它既不说是哪个依赖缺失，
        // 也不区分"文件不存在"与"依赖不存在"。
        //
        // 为什么不能用 `dotnet/` 里的那份：`nethost.dll` 由原生 shim 在
        // `LoadLibrary` 时按默认搜索顺序解析（exe 目录 → 系统目录 → PATH），
        // 而宿主 DLL 是用 `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR` 加载的，
        // 该标志只影响**被加载 DLL 自身所在目录**的解析 —— 所以把它放在
        // 宿主旁边正是正确位置，放进子目录反而找不到。
        {
            const QString nethost = QFileInfo(sdk.scriptHostDll).absolutePath() + "/nethost.dll";
            if (!QFileInfo::exists(nethost)) {
                if (err)
                    *err = QStringLiteral(
                        "SDK 缺少 nethost.dll（C# 脚本宿主的依赖）—— 请重新执行 "
                        "cmake --install 安装完整 SDK。\n"
                        "（缺它时 ShitScriptHost.dll 会加载失败，错误码 126）");
                return false;
            }
            if (!copyFile(nethost, outDir + "/nethost.dll", err)) return false;
            info(QStringLiteral("✓ nethost.dll（脚本宿主的运行时依赖）"));
        }

        // 4c. .NET 运行时（宿主 boot 所需的 hostfxr/hostpolicy + CoreCLR 全家）
        //
        // 导出形态选择「自包含」而不是「框架依赖」：后者要求玩家自己装 .NET，
        // 而"导出包双击可跑"是 Phase 3.6 的验收标准。代价是约 +60MB
        //（真机 CoreCLR 就这个量级），换来的是零前提的绿色包 —— 值得。
        //
        // 布局：包根目录下的 `dotnet/`，宿主 DLL 按**自己所在目录**解析它
        //（见 ShitScriptHost 的 dotnet root 探测：先 DOTNET_ROOT，再看
        //  exe 同目录的 dotnet/，最后回退系统安装）。
        const QString dotnetDir = outDir + "/dotnet";
        for (const QString &f : dotnet.runtimeFiles) {
            if (!copyFile(f, dotnetDir + "/" + QFileInfo(f).fileName(), err)) return false;
        }
        info(QStringLiteral("✓ dotnet/（.NET 运行时，%1 个文件，约 %2 MB）")
             .arg(dotnet.runtimeFiles.size())
             .arg(qMax(1, dirSizeMb(dotnet.runtimeFiles))));

    } else if (havePluginDll) {
        if (!copyFile(pluginDll, outDir + "/" + QFileInfo(pluginDll).fileName(), err)) return false;
        info(QStringLiteral("✓ %1（游戏脚本）").arg(QFileInfo(pluginDll).fileName()));
    } else if (!pluginDll.isEmpty()) {
        // 项目配了脚本插件但未构建 → 直接失败（导出可运行的游戏包必须带脚本 DLL）
        if (err)
            *err = QStringLiteral("插件 DLL 未构建（%1）——请在编辑器按 Ctrl+B 构建脚本后再导出").arg(pluginDll);
        return false;
    }

    // 5. Assets 整目录 + 场景路径改写
    if (QDir(project.assetsDir()).exists()) {
        if (!copyDirectory(project.assetsDir(), outDir + "/Assets", err)) return false;
        info(QStringLiteral("✓ Assets/（%1）").arg(project.assetsDir()));
    } else {
        info(QStringLiteral("⚠ 项目无 Assets/ 目录，跳过"));
    }

    json scene;
    {
        QFile f(options.scenePath);
        if (!f.open(QIODevice::ReadOnly)) {
            if (err) *err = QStringLiteral("无法读取场景：%1").arg(options.scenePath);
            return false;
        }
        try {
            scene = json::parse(f.readAll().toStdString());
        } catch (const std::exception &e) {
            if (err) *err = QStringLiteral("场景解析失败：%1（%2）").arg(options.scenePath, e.what());
            return false;
        }
    }

    QStringList conflicts;
    rewriteResourcePaths(scene, project.rootDir(), outDir, &conflicts);
    for (const QString &c : conflicts) info(QStringLiteral("⚠ %1").arg(c));

    const QString sceneRel = QStringLiteral("Scenes/%1").arg(QFileInfo(options.scenePath).fileName());
    {
        QDir().mkpath(QFileInfo(outDir + "/" + sceneRel).absolutePath());
        QFile f(outDir + "/" + sceneRel);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (err) *err = QStringLiteral("无法写入导出场景：%1").arg(outDir + "/" + sceneRel);
            return false;
        }
        f.write(scene.dump(2).c_str());
        f.flush();
    }
    info(QStringLiteral("✓ %1（资源路径已改写为导出包内相对路径）").arg(sceneRel));

    // 7. config.json：scene + plugins + inputMappings（引擎 Config 会合并读取 inputMappings）
    //
    // **C# 脚本不进 plugins 数组**：`plugins` 是 C++ 插件的加载列表
    //（`PluginManager` 会按导出 ABI 函数检查每个 DLL），而 C# 程序集是托管
    // 程序集 —— 塞进去会让 `PluginManager` 加载失败并在日志里刷一条 ERROR。
    // 托管程序集由 `ShitScriptHost.dll` 自己按 `scriptAssembly` 字段加载。
    json cfg;
    cfg["scene"] = sceneRel.toStdString();
    if (isManagedProject) {
        cfg["scriptAssembly"] = QFileInfo(dotnet.assembly).fileName().toStdString();
    } else if (!pluginDll.isEmpty() && QFileInfo::exists(pluginDll)) {
        cfg["plugins"] = json::array();
        cfg["plugins"].push_back({
            { "name", (project.name() + "Scripts").toStdString() },
            { "path", QFileInfo(pluginDll).fileName().toStdString() },
        });
    }
    if (project.inputMappings().is_object() && !project.inputMappings().empty())
        cfg["inputMappings"] = project.inputMappings();
    {
        QDir().mkpath(QFileInfo(outDir + "/config.json").absolutePath());
        QFile f(outDir + "/config.json");
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (err) *err = QStringLiteral("无法写入导出配置：%1").arg(outDir + "/config.json");
            return false;
        }
        f.write(cfg.dump(2).c_str());
        f.flush();
    }
    info(QStringLiteral("✓ config.json（scene=%1）").arg(sceneRel));

    info(QStringLiteral("── 导出完成：%1 ——双击 %2 即可运行（已内置 chdir 到自身目录）──")
         .arg(gameName, gameName + ".exe"));
    return true;
}