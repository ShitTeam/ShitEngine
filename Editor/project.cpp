#include "project.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>

namespace {

/// 读 qrc 资源为文本；失败返回空串
QString readText(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return QString();
    QTextStream ts(&f);
    return ts.readAll();
}

/// 模板占位替换：{{KEY}} → value。占位用 {{ }} 避开 CMake 的 ${ } 语法冲突。
QString renderTemplate(const QString &text,
                        std::initializer_list<std::pair<const char *, QString>> values)
{
    QString out = text;
    for (const auto &kv : values)
        out.replace(QStringLiteral("{{%1}}").arg(QLatin1String(kv.first)), kv.second);
    return out;
}

/// 写入文件（不存在则创建，已存在则截断）
bool writeFile(const QString &path, const QString &content)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) return false;
    f.write(content.toUtf8());
    f.flush();
    return true;
}

/// 依序确保目录存在
bool ensureDirs(const QStringList &dirs)
{
    for (const QString &d : dirs)
        if (!QDir().mkpath(d)) return false;
    return true;
}

constexpr int kProjectConfigVersion = 1;

/// C# 保留关键字（不能直接作类名；生成脚本时统一拒绝）
const QSet<QString> &csharpKeywords()
{
    static const QSet<QString> kKeywords = {
        "abstract", "as", "base", "bool", "break", "byte", "case", "catch", "char",
        "checked", "class", "const", "continue", "decimal", "default", "delegate",
        "do", "double", "else", "enum", "event", "explicit", "extern", "false",
        "finally", "fixed", "float", "for", "foreach", "goto", "if", "implicit",
        "in", "int", "interface", "internal", "is", "lock", "long", "namespace",
        "new", "null", "object", "operator", "out", "override", "params", "private",
        "protected", "public", "readonly", "ref", "return", "sbyte", "sealed",
        "short", "sizeof", "stackalloc", "static", "string", "struct", "switch",
        "this", "throw", "true", "try", "typeof", "uint", "ulong", "unchecked",
        "unsafe", "ushort", "using", "virtual", "void", "volatile", "while",
    };
    return kKeywords;
}

bool isCSharpIdentifier(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    return re.match(name).hasMatch() && !csharpKeywords().contains(name);
}

/// 把项目名转成可用作 namespace 的标识符（空格/连字符等非法字符替换为 '_'）
QString sanitizeCSharpNamespace(const QString &raw)
{
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw) {
        if (c.isLetterOrNumber() || c == '_')
            out.append(c);
        else
            out.append('_');
    }
    if (out.isEmpty())
        out = QStringLiteral("Game");
    if (out.front().isDigit() || csharpKeywords().contains(out))
        out.prepend('_');
    return out;
}

} // namespace

bool Project::open(const QString &rootDir)
{
    m_valid = false;
    m_rootDir = QDir(rootDir).absolutePath();

    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly)) {
        setError(QStringLiteral("项目根目录下没有 config.json: %1").arg(m_rootDir));
        return false;
    }

    try {
        m_config = nlohmann::json::parse(f.readAll().toStdString());
    } catch (const std::exception &e) {
        setError(QStringLiteral("config.json 解析失败: %1").arg(QString::fromUtf8(e.what())));
        return false;
    }

    if (!m_config->is_object() || !m_config->contains("name")) {
        setError(QStringLiteral("config.json 结构无效（缺少 name 字段）"));
        return false;
    }

    m_valid = true;
    return true;
}

bool Project::create(const QString &rootDir, const QString &name,
                     const QString &sdkDir, bool withScripts)
{
    return create(rootDir, name, sdkDir, withScripts, ScriptLanguage::Cpp);
}

bool Project::create(const QString &rootDir, const QString &name,
                     const QString &sdkDir, bool withScripts, ScriptLanguage language)
{
    m_valid = false;
    m_rootDir = QDir(rootDir).absolutePath();
    const QString projectName = name.trimmed();
    if (projectName.isEmpty()) {
        setError(QStringLiteral("项目名为空"));
        return false;
    }

    const QStringList dirs = {
        m_rootDir,
        m_rootDir + "/Scenes",
        m_rootDir + "/Assets",
        m_rootDir + "/.shitengine",
        m_rootDir + "/bin",
        m_rootDir + "/build",
    };
    QStringList withScriptDirs = dirs;
    if (withScripts) {
        // C++ 需要 src/ 与 generated/reflection/（反射扫描输出）；
        // C# 只需要一个扁平目录（.csproj 默认把 *.cs 都收进来）。
        withScriptDirs << m_rootDir + "/Scripts/src";
        if (language == ScriptLanguage::Cpp)
            withScriptDirs << m_rootDir + "/Scripts/generated/reflection";
    }
    if (!ensureDirs(withScripts ? withScriptDirs : dirs)) {
        setError(QStringLiteral("无法创建项目目录: %1").arg(m_rootDir));
        return false;
    }

    // ── config.json ──
    nlohmann::json doc;
    doc["name"] = projectName.toStdString();
    doc["version"] = kProjectConfigVersion;
    doc["engine"]["sdkDir"] = sdkDir.trimmed().toStdString();
    // 默认输入映射（项目设置页可改；让新项目开箱即用动作/轴 API）
    doc["inputMappings"]["actions"]["Jump"] = { "Space" };
    doc["inputMappings"]["actions"]["Sprint"] = { "Left Shift" };
    doc["inputMappings"]["axes"]["Horizontal"] = { { "negative", { "A" } }, { "positive", { "D" } } };
    doc["inputMappings"]["axes"]["Vertical"] = { { "negative", { "S" } }, { "positive", { "W" } } };

    // 脚本语言显式落盘（老项目没有这个字段 → 加载时按磁盘推断为 Cpp）
    if (withScripts)
        doc["scriptLanguage"] = scriptLanguageId(language).toStdString();

    if (withScripts) {
        const std::string dllName = scriptTargetName(projectName).toStdString();
        if (language == ScriptLanguage::Cpp) {
            // C++ 插件走 PluginManager：写进 plugins 数组
            doc["plugins"] = nlohmann::json::array();
            doc["plugins"].push_back({
                { "name", (projectName + "Scripts").toStdString() },
                { "path", "bin/" + dllName + ".dll" },
            });
        } else {
            // C# 程序集**不进 plugins**：那是 C++ 插件的加载列表
            //（PluginManager 会按导出函数检查每个 DLL），托管程序集由
            // ShitScriptHost 按 scriptAssembly 字段加载。
            doc["scriptAssembly"] = "bin/" + dllName + ".dll";
        }
    }
    m_config = std::move(doc);
    if (!writeConfigFile()) {
        setError(QStringLiteral("无法写入 %1").arg(configPath()));
        return false;
    }

    // ── .gitignore ──
    // C# 项目还要忽略 obj/（dotnet 的中间产物）与 NuGet 缓存
    writeFile(m_rootDir + "/.gitignore",
              language == ScriptLanguage::CSharp && withScripts
                  ? QStringLiteral("build/\nbin/\nobj/\n.shitengine/\n*.user\n")
                  : QStringLiteral("build/\nbin/\n.shitengine/\n"));

    // ── 脚本工程（模板渲染，资源见 Editor/templates/）──
    if (withScripts) {
        if (language == ScriptLanguage::CSharp) {
            if (!createCSharpScriptProject(projectName))
                return false;
        } else {
            if (!createCppScriptProject(projectName, sdkDir))
                return false;
        }
    }

    m_valid = true;
    return true;
}

bool Project::createCppScriptProject(const QString &projectName, const QString &sdkDir)
{
    const QString dllName = scriptTargetName(projectName);
    const QString sdk = sdkDir.trimmed();

    // 根 CMakeLists.txt：仅 IDE 便利——CLion / Visual Studio 打开项目根目录
    // 即得到完整 CMake 工程（编译入口仍是 Scripts/，现有构建流程不受影响）
    const QString rootCmake = renderTemplate(
        QStringLiteral("cmake_minimum_required(VERSION 3.16)\n"
                       "project(\"{{PROJECT_NAME}}\" LANGUAGES CXX)\n\n"
                       "add_subdirectory(Scripts)\n"),
        { { "PROJECT_NAME", projectName } });

    const QString cmake = renderTemplate(
        readText(QStringLiteral(":/templates/scripts/CMakeLists.txt.in")),
        { { "PROJECT_NAME", projectName },
          { "SCRIPT_DLL_NAME", dllName },
          { "SDK_DIR", sdk } });
    const QString exportSrc = renderTemplate(
        readText(QStringLiteral(":/templates/scripts/plugin_export.cpp.in")),
        { { "PLUGIN_NAME", projectName },
          { "PLUGIN_VERSION", "0.1.0" } });
    const QString behaviors = readText(QStringLiteral(":/templates/scripts/Behaviors.h.in"));

    const QString srcDir = m_rootDir + "/Scripts/src";
    if (!writeFile(m_rootDir + "/CMakeLists.txt", rootCmake)
        || !writeFile(m_rootDir + "/Scripts/CMakeLists.txt", cmake)
        || !writeFile(srcDir + "/plugin_export.cpp", exportSrc)
        || !writeFile(srcDir + "/Behaviors.h", behaviors)) {
        setError(QStringLiteral("无法生成脚本工程模板文件"));
        return false;
    }
    return true;
}

bool Project::createCSharpScriptProject(const QString &projectName)
{
    const QString dllName = scriptTargetName(projectName);
    const QString sdk = sdkDir().trimmed();

    // 托管 SDK 程序集目录（脚本工程要引用它编译）。
    //
    // 约定：SDK 安装目录下的 `lib/dotnet/`（与 Engine/CMakeLists.txt 的
    // install 段一致）。找不到时**不阻断项目创建** —— 用户可能先建项目、
    // 后装 SDK。模板里留成相对属性，构建时由 ScriptBuilder 传实际路径。
    const QString scriptingDir = sdk.isEmpty() ? QString()
                                               : sdk + "/lib/dotnet";

    const QString csproj = renderTemplate(
        readText(QStringLiteral(":/templates/scripts/ShitScripts.csproj.in")),
        { { "PROJECT_NAME", projectName },
          { "SCRIPT_DLL_NAME", dllName },
          { "SCRIPTING_DIR", scriptingDir } });

    // 起始示例脚本 —— 让"新建项目 → Ctrl+B → 挂组件"这条链开箱可跑，
    // 而不是让用户面对一个空工程猜怎么写第一个类。
    const QString sample = readText(QStringLiteral(":/templates/scripts/Player.cs.in"));

    const QString srcDir = m_rootDir + "/Scripts/src";
    if (!writeFile(scriptsDir() + "/" + dllName + ".csproj", csproj)
        || !writeFile(srcDir + "/Player.cs", sample)) {
        setError(QStringLiteral("无法生成 C# 脚本工程模板文件"));
        return false;
    }
    return true;
}

bool Project::createCSharpScript(const QString &baseDir, const QString &scriptName,
                                 QString *createdPath)
{
    if (!m_valid) {
        setError(QStringLiteral("没有打开项目"));
        return false;
    }

    // 目标工程必须是 C# 脚本工程（SDK 风格 .csproj 才会把 Scripts/ 下的 .cs 收进来）
    const QString csproj = scriptsDir() + "/" + scriptTargetName(name()) + ".csproj";
    if (!QFileInfo::exists(csproj)) {
        setError(QStringLiteral("当前项目不是 C# 脚本工程（缺少 %1）。\n"
                                "请在「新建项目」时选择 C# 脚本语言并生成脚本工程。")
                     .arg(csproj));
        return false;
    }

    QString className = scriptName.trimmed();
    if (className.endsWith(QStringLiteral(".cs"), Qt::CaseInsensitive))
        className.chop(3);
    if (!isCSharpIdentifier(className)) {
        setError(QStringLiteral("脚本名无效：%1\n"
                                "类名只能包含字母、数字、下划线，首字符不能是数字，且不能是 C# 关键字。")
                     .arg(scriptName));
        return false;
    }

    // 落盘目录：在 Scripts/ 内则尊重用户选中的目录，否则回落到 Scripts/src
    const QString scriptsRoot = QDir::cleanPath(scriptsDir());
    QString targetDir;
    if (!baseDir.trimmed().isEmpty()) {
        const QString candidate = QDir::cleanPath(baseDir);
        const QString rel = QDir(scriptsRoot).relativeFilePath(candidate);
        if (rel == QStringLiteral(".") || (!rel.startsWith(QStringLiteral(".."))
                                           && !QDir::isAbsolutePath(rel))) {
            targetDir = candidate;
        }
    }
    if (targetDir.isEmpty())
        targetDir = scriptsRoot + "/src";
    if (!QDir().mkpath(targetDir)) {
        setError(QStringLiteral("无法创建脚本目录：%1").arg(targetDir));
        return false;
    }

    // 同名文件 / 同名类都拒绝：C# 不允许同一程序集里出现两个同名类，
    // 只查目标目录会漏掉「另一个子目录里已有同名类」这种编译期错误。
    const QString targetPath = QDir(targetDir).filePath(className + ".cs");
    if (QFileInfo::exists(targetPath)) {
        setError(QStringLiteral("脚本文件已存在：%1").arg(targetPath));
        return false;
    }
    const QRegularExpression classRe(
        QStringLiteral("\\bclass\\s+%1\\b").arg(QRegularExpression::escape(className)));
    QDirIterator it(scriptsRoot, { QStringLiteral("*.cs") }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString existing = it.next();
        QFile f(existing);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        const QString content = QString::fromUtf8(f.readAll());
        if (classRe.match(content).hasMatch()) {
            setError(QStringLiteral("脚本目录中已存在同名类 %1：%2").arg(className, existing));
            return false;
        }
    }

    const QString templateText = readText(QStringLiteral(":/templates/scripts/Script.cs.in"));
    if (templateText.isEmpty()) {
        setError(QStringLiteral("无法读取 C# 脚本模板资源"));
        return false;
    }
    const QString content = renderTemplate(templateText, {
        { "CLASS_NAME", className },
        { "NAMESPACE", sanitizeCSharpNamespace(name()) },
    });
    if (!writeFile(targetPath, content)) {
        setError(QStringLiteral("写入脚本文件失败：%1").arg(targetPath));
        return false;
    }
    if (createdPath)
        *createdPath = QDir::cleanPath(targetPath);
    return true;
}

bool Project::saveConfig() const
{
    return writeConfigFile();
}

// ── 路径 ────────────────────────────────────────────────

QString Project::configPath() const { return m_rootDir + "/config.json"; }
QString Project::stateDir() const { return m_rootDir + "/.shitengine"; }
QString Project::stateFilePath() const { return m_rootDir + "/.shitengine/state.ini"; }
QString Project::assetsDir() const { return m_rootDir + "/Assets"; }
QString Project::scriptsDir() const { return m_rootDir + "/Scripts"; }
QString Project::buildDir() const { return m_rootDir + "/build/editor-scripts"; }   // 避开 VSCode 根工程 build/Scripts 输出（Windows 大小写不敏感会撞目录）
QString Project::buildOutDir() const { return m_rootDir + "/build/out"; }
QString Project::binDir() const { return m_rootDir + "/bin"; }

// ── 脚本语言（P35 / Phase 3.4）────────────────────────────

QString Project::scriptLanguageId(ScriptLanguage language)
{
    switch (language) {
        case ScriptLanguage::CSharp: return QStringLiteral("csharp");
        case ScriptLanguage::Cpp:
        default:                     return QStringLiteral("cpp");
    }
}

Project::ScriptLanguage Project::scriptLanguageFromId(const QString &id)
{
    const QString v = id.trimmed().toLower();
    if (v == QLatin1String("csharp") || v == QLatin1String("cs") || v == QLatin1String("c#"))
        return ScriptLanguage::CSharp;
    // 默认 Cpp：老项目（config.json 没有这个字段）必须继续走原来的 CMake 路径。
    // 默认成 CSharp 会让所有已有项目下次构建时突然改用 dotnet。
    return ScriptLanguage::Cpp;
}

Project::ScriptLanguage Project::scriptLanguage() const
{
    if (m_config) {
        const auto it = m_config->find("scriptLanguage");
        if (it != m_config->end() && it->is_string()) {
            return scriptLanguageFromId(QString::fromStdString(it->get<std::string>()));
        }
    }

    // config.json 里没有该字段：按磁盘现状推断（老项目兼容）。
    //
    // 判据优先级：.csproj 存在 → C#；CMakeLists.txt 存在 → C++。
    // 两者都存在是**异常**（有人手动混了），此时按 C++ 处理 —— 因为那是
    // 历史路径，且旧行为"能用"比"猜对意图"更重要。
    const QDir scripts(scriptsDir());
    if (!scripts.exists()) return ScriptLanguage::Cpp;
    const QStringList csproj =
        scripts.entryList({ QStringLiteral("*.csproj") }, QDir::Files);
    if (!csproj.isEmpty() && !QFileInfo::exists(scriptsDir() + "/CMakeLists.txt"))
        return ScriptLanguage::CSharp;

    return ScriptLanguage::Cpp;
}

void Project::setScriptLanguage(ScriptLanguage language)
{
    if (!m_config) return;
    (*m_config)["scriptLanguage"] = scriptLanguageId(language).toStdString();
}

QString Project::scriptProjectFile() const
{
    if (scriptLanguage() == ScriptLanguage::CSharp) {
        // 与 create() 里的模板落盘位置一致
        return scriptsDir() + "/" + scriptTargetName(name()) + ".csproj";
    }
    return scriptsDir() + "/CMakeLists.txt";
}

QString Project::scriptAssemblyPath() const
{
    // 判定用**磁盘实际有什么**，不用 scriptLanguage() 的声明 ——
    // 用户可能手动加了/删了工程文件，而"声明 C# 但磁盘上只有 CMakeLists"时
    // 按声明解析会指向一个永远不存在的 bin/*.dll。
    const QString csproj = scriptsDir() + "/" + scriptTargetName(name()) + ".csproj";
    if (QFileInfo::exists(csproj))
        return QDir::cleanPath(binDir() + "/" + scriptTargetName(name()) + ".dll");

    // C++ 插件：路径来自 config.plugins[0].path
    return pluginDllPath();
}

// ── 配置 ────────────────────────────────────────────────

QString Project::name() const
{
    return m_config ? QString::fromStdString(m_config->value("name", "")) : QString();
}

QString Project::sdkDir() const
{
    if (!m_config) return QString();
    const auto it = m_config->find("engine");
    if (it == m_config->end() || !it->is_object()) return QString();
    return QString::fromStdString(it->value("sdkDir", ""));
}

void Project::setSdkDir(const QString &dir)
{
    if (!m_config) return;
    (*m_config)["engine"]["sdkDir"] = dir.trimmed().toStdString();
}

QString Project::scenePath() const
{
    if (!m_config) return QString();
    const auto it = m_config->find("scene");
    if (it == m_config->end() || !it->is_string()) return QString();
    const std::string rel = it->get<std::string>();
    if (rel.empty()) return QString();
    return QDir::cleanPath(QDir(m_rootDir).absoluteFilePath(QString::fromStdString(rel)));
}

void Project::setScenePath(const QString &absolutePath)
{
    if (!m_config) return;
    const QString path = QDir::cleanPath(absolutePath);
    if (path.isEmpty()) {           // 空 = 未配置启动场景 → 移除字段
        m_config->erase("scene");
        return;
    }
    const QDir root(m_rootDir);
    const QString rel = root.relativeFilePath(path);
    if (rel.isEmpty() || rel == "." || rel.startsWith("..")) {
        m_config->erase("scene");   // 项目根之外不记录
        return;
    }
    (*m_config)["scene"] = rel.toStdString();
}

nlohmann::json Project::inputMappings() const
{
    if (!m_config) return nlohmann::json::object();
    const auto it = m_config->find("inputMappings");
    if (it == m_config->end() || !it->is_object()) return nlohmann::json::object();
    return *it;
}

void Project::setInputMappings(const nlohmann::json &mappings)
{
    if (!m_config) return;
    if (mappings.is_object() && !mappings.empty()) {
        (*m_config)["inputMappings"] = mappings;
    } else {
        m_config->erase("inputMappings");
    }
}

QString Project::ideExePath() const
{
    if (!m_config) return QString();
    const auto it = m_config->find("editor");
    if (it == m_config->end() || !it->is_object()) return QString();
    return QString::fromStdString(it->value("ideExe", ""));
}

void Project::setIdeExePath(const QString &path)
{
    if (!m_config) return;
    const QString p = QDir::cleanPath(path.trimmed());
    if (p.isEmpty()) {
        auto it = m_config->find("editor");
        if (it != m_config->end() && it->is_object()) {
            it->erase("ideExe");
            if (it->empty()) m_config->erase("editor");
        }
        return;
    }
    (*m_config)["editor"]["ideExe"] = QDir::toNativeSeparators(p).toStdString();
}

QString Project::pluginDllPath() const
{
    if (!m_config) return QString();
    const auto it = m_config->find("plugins");
    if (it == m_config->end() || !it->is_array() || it->empty()) return QString();
    const std::string rel = it->front().value("path", "");
    if (rel.empty()) return QString();
    return QDir::cleanPath(QDir(m_rootDir).absoluteFilePath(QString::fromStdString(rel)));
}

QString Project::pluginDllFileName() const
{
    const QString p = pluginDllPath();
    return p.isEmpty() ? QString() : QFileInfo(p).fileName();
}

QString Project::scriptTargetName() const
{
    return scriptTargetName(name());
}

QString Project::scriptTargetName(const QString &projectName)
{
    return projectName + "Scripts";
}

bool Project::hasScripts() const
{
    // 两种脚本工程都算「有脚本」：
    //   C++ = Scripts/CMakeLists.txt
    //   C#  = Scripts/<Name>Scripts.csproj
    //
    // 按**实际存在**判断而不是按 scriptLanguage()：用户可能手动加了工程文件，
    // 也可能删了。这里回答的是"有没有东西可构建"，不是"声明的是什么语言"。
    if (QFileInfo::exists(m_rootDir + "/Scripts/CMakeLists.txt")) return true;
    const QDir scripts(scriptsDir());
    if (!scripts.exists()) return false;
    return !scripts.entryList({ QStringLiteral("*.csproj") }, QDir::Files).isEmpty();
}

// ── 内部 ────────────────────────────────────────────────

bool Project::writeConfigFile() const
{
    if (!m_config) return false;
    return writeFile(configPath(), QString::fromStdString(m_config->dump(2)));
}

void Project::setError(const QString &msg)
{
    m_error = msg;
}