#ifndef PROJECT_H
#define PROJECT_H

#include <QString>
#include <QStringList>

#include <nlohmann/json.hpp>

#include <optional>

/// 项目模型：一个项目 = 目录 + config.json（配置）+ .shitengine/（编辑器私有状态）。
///
/// 目录骨架：
///   <Root>/config.json          项目配置（name / engine.sdkDir / plugins / scene）
///   <Root>/Scenes/              场景目录（初始 Main.scene）
///   <Root>/Assets/              资源目录
///   <Root>/Scripts/             C++ 脚本工程（插件 DLL 源码）
///   <Root>/build/               CMake 缓存（gitignore）
///   <Root>/bin/                 DLL 产物（gitignore）
///   <Root>/.shitengine/state.ini 编辑器状态（dock/几何/最近场景，QSettings IniFormat）
///   <Root>/.gitignore
class Project
{
public:
    Project() = default;

    /// 脚本语言 —— 决定脚本工程用哪套工具链构建（P35 / Phase 3.4）
    ///
    /// **为什么需要这个概念而不是"看目录里有什么"**：C++ 脚本工程用
    /// `Scripts/CMakeLists.txt`，C# 用 `Scripts/<Name>Scripts.csproj`。
    /// 两者都在 `Scripts/` 下，靠探测文件存在性来决定构建路径在**新建项目**
    /// 时可行，但在"用户手动删了一个文件"之后就会静默走错分支（拿 cmake 去
    /// 配一个只有 .csproj 的目录 → 报错看不懂）。显式记录在 config.json 里，
    /// 加载时读取、缺失时按磁盘现状推断 —— 两条路都留着，但**推断只作为
    /// 老项目的兼容兜底**，不作为新项目的主要依据。
    enum class ScriptLanguage {
        Cpp,      ///< C++ 脚本工程（CMake + 插件 DLL）——历史路径，行为一字不改
        CSharp,   ///< C# 脚本工程（.csproj + 程序集）——Phase 3.4 新增
    };

    /// 打开已有项目目录：读 config.json 校验。成功返回 true。
    /// 根目录下无 config.json → 视为非法项目（error() 可查原因）。
    bool open(const QString &rootDir);

    /// 新建项目骨架：建目录 + 写 config.json/.gitignore/.shitengine 占位，返回 true。
    /// 不会创建场景文件（由编辑器用引擎序列化生成，保证格式正确）。
    bool create(const QString &rootDir, const QString &name,
                const QString &sdkDir, bool withScripts);

    /// 新建项目骨架（带脚本语言选择，P35 / Phase 3.4）
    ///
    /// 与上面的三参数重载的区别只有"脚本工程用哪套模板"。保留旧重载是因为
    /// 向导之外还有几个调用点（测试、命令行、未来的导入流程），它们不需要
    /// 关心语言 —— 让它们继续用默认值（C++，历史行为）比逐个改更安全。
    bool create(const QString &rootDir, const QString &name,
                const QString &sdkDir, bool withScripts, ScriptLanguage language);

    /// 保存 config.json 回磁盘（如场景/插件路径变化后）
    bool saveConfig() const;

    bool isValid() const { return m_valid; }
    QString error() const { return m_error; }

    /// 脚本语言（config.json 的 `scriptLanguage`；缺失时按磁盘现状推断）
    ScriptLanguage scriptLanguage() const;
    /// 设置脚本语言（仅写入内存，调用 saveConfig 落盘）
    void setScriptLanguage(ScriptLanguage language);
    /// 脚本语言的字符串形式（"cpp" / "csharp"），写入 config.json
    static QString scriptLanguageId(ScriptLanguage language);
    /// 从字符串解析；无法识别返回 Cpp（向后兼容：老项目没有这个字段）
    static ScriptLanguage scriptLanguageFromId(const QString &id);
    /// 脚本工程的构建入口文件绝对路径（C++ = CMakeLists.txt；C# = .csproj）
    QString scriptProjectFile() const;

    // ---- 路径 ----
    QString rootDir() const { return m_rootDir; }
    QString configPath() const;
    QString stateDir() const;      ///< .shitengine/
    QString stateFilePath() const; ///< .shitengine/state.ini
    QString assetsDir() const;     ///< Assets/
    QString scriptsDir() const;    ///< Scripts/
    QString buildDir() const;      ///< build/editor-scripts（CMake 缓存；避开 VSCode 对根工程 build/Scripts 子目录的输出，Windows 大小写不敏感会撞目录）
    QString buildOutDir() const;   ///< build/out（构建产物临时目录，避开编辑器占用 bin/）
    QString binDir() const;        ///< bin/
    QString scenesDir() const { return rootDir() + "/Scenes"; }

    // ---- 配置 ----
    QString name() const;
    /// 引擎 SDK 绝对路径（构建脚本工程时 find_package 用）
    QString sdkDir() const;
    void setSdkDir(const QString &dir);
    /// 项目启动场景绝对路径（config.scene 相对根解析；未配置返回空）
    QString scenePath() const;
    /// 记录场景路径（config.scene 写相对项目根的路径，空则移除该字段）
    void setScenePath(const QString &absolutePath);
    /// 单个插件 DLL 绝对路径（config.plugins[].path 按项目根解析）
    QString pluginDllPath() const;
    /// 插件 DLL 基础文件名（不含路径，如 "MyProjectScripts.dll"；无插件返回空）
    QString pluginDllFileName() const;
    /// 脚本工程输出 DLL 名（不含扩展名，如 "MyProjectScripts"）
    QString scriptTargetName() const;
    /// 由项目名推导 DLL 名（静态，供文档/向导使用）
    static QString scriptTargetName(const QString &projectName);

    /**
     * @brief 脚本产物的**绝对路径**（按脚本语言分派，Phase 3.4 收尾）
     *
     * C++  → `config.plugins[0].path`（`pluginDllPath()`，插件 DLL）
     * C#   → `bin/<Name>Scripts.dll`（`dotnet build` 的 `<OutputPath>..\bin\`）
     *
     * **为什么必须统一到一个入口**：C# 项目的 config.json 刻意**不写 `plugins`**
     * （那是 C++ 插件的加载列表，塞进托管程序集会让 `PluginManager` 报缺导出函数），
     * 所以 `pluginDllPath()` 对 C# 项目**恒为空**。此前导出与编辑器预览各自
     * 用 `pluginDllPath()` 找 C# 程序集，两条路都必然失败，且失败信息是
     * 「未构建」—— 把「路径解析错了」伪装成「你没构建」。
     *
     * 返回的路径**不保证存在**（调用方自己判 `QFileInfo::exists`）；
     * 无脚本或无法推导时返回空串。
     */
    QString scriptAssemblyPath() const;

    bool hasScripts() const;   ///< Scripts/CMakeLists.txt 或 Scripts/<Name>Scripts.csproj 是否存在

    /**
     * @brief 在 C# 脚本工程中新建一个脚本文件（编辑器资源面板「新建 C# 脚本…」用）
     *
     * 校验类名（合法标识符 + 非关键字）与全 Scripts/ 目录下的同名类，渲染
     * `:/templates/scripts/Script.cs.in` 并落盘到 `baseDir`（若它在 Scripts/ 内）
     * 或 `Scripts/src/`。失败原因写进 `error()`。
     */
    bool createCSharpScript(const QString &baseDir, const QString &scriptName,
                            QString *createdPath = nullptr);

    // ---- 输入映射（config.json 的 inputMappings 段，与引擎 settings.json 同构）----
    /// 输入映射配置；项目未配置时返回空对象
    nlohmann::json inputMappings() const;
    /// 写输入映射（空对象 → 移除该段）
    void setInputMappings(const nlohmann::json &mappings);

    // ---- 代码编辑器（config.json 的 editor.ideExe）----
    /// 项目配置的 IDE 可执行文件绝对路径（空 = 未配置，打开代码时引导去设置）
    QString ideExePath() const;
    void setIdeExePath(const QString &path);

private:
    bool writeConfigFile() const;
    void setError(const QString &msg);

    /// 生成 C++ 脚本工程模板（CMake + 插件导出 + Behaviors.h）
    bool createCppScriptProject(const QString &projectName, const QString &sdkDir);

    /// 生成 C# 脚本工程模板（.csproj + 起始 Player.cs）
    bool createCSharpScriptProject(const QString &projectName);

    std::optional<nlohmann::json> m_config;
    QString m_rootDir;
    QString m_error;
    bool m_valid = false;
};
#endif