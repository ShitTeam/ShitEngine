#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Plugin/PluginManager.h"

#include "ShitEngine/Core/Log.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

#ifdef _WIN32
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <Windows.h>
#else
    #include <dlfcn.h>
#endif

namespace Shit {

// ── 最近一次加载失败描述（P33：编辑器弹窗提示用）──
namespace {
    std::string g_lastLoadError;
    void setLoadError(const std::string& msg) {
        g_lastLoadError = msg;
        ST_CORE_ERROR("[PluginManager] {}", msg);
    }
}

const std::string& PluginManager::GetLastLoadError() {
    return g_lastLoadError;
}

// ── 平台抽象 ────────────────────────────────────────────

void* PluginManager::loadLibrary(const std::string& path) {
#ifdef _WIN32
    // 宽字符路径（非 ASCII 目录下 LoadLibraryA 解码失败）
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    std::wstring wpath(size_t(wlen > 0 ? wlen : 1), L'\0');
    if (wlen > 0)
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), wlen);
    // DLL_LOAD_DIR：插件自带依赖（与插件同目录的 DLL）可被解析。
    // 引擎 DLL 不受影响——插件按名导入 ShitEngine.dll，进程内已加载同名引擎模块
    // 时加载器直接复用内存实例，不会从磁盘再加载第二份。
    HMODULE h = LoadLibraryExW(wpath.c_str(), nullptr,
                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!h && GetLastError() == ERROR_INVALID_PARAMETER) {
        // 老系统不支持搜索标志（KB2533623 之前），回退普通加载
        h = LoadLibraryW(wpath.c_str());
    }
    return reinterpret_cast<void*>(h);
#else
    return dlopen(path.c_str(), RTLD_LAZY);
#endif
}

void* PluginManager::getSymbol(void* handle, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}

void PluginManager::freeLibrary(void* handle) {
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

// ── 加载单个插件 ────────────────────────────────────────

bool PluginManager::loadPlugin(const std::string& path) {
    void* handle = loadLibrary(path);
    if (!handle) {
#ifdef _WIN32
        const DWORD err = GetLastError();
        std::string hint;
        if (err == ERROR_MOD_NOT_FOUND) {
            // 126：插件自身存在，但其依赖（最常见为引擎 DLL）按名未找到——
            // 插件按构建时的名字导入 ShitEngine.dll，若宿主进程内的引擎模块名不同
            // （如旧命名的 ShitEngine-d.dll / libShitEngine.dll），加载器无法复用也不会搜索插件目录
            hint = "——126 通常是插件的依赖 DLL 未找到：请确认编辑器与插件使用同名引擎 DLL 构建（ShitEngine.dll）";
        }
        setLoadError(fmt::format("加载插件失败 {}（GetLastError={}）{}", path, err, hint));
#else
        setLoadError(fmt::format("加载插件失败 {}（dlerror={}）", path, dlerror()));
#endif
        return false;
    }

    LoadedPlugin plugin;
    plugin.handle = handle;
    plugin.path   = path;

    // ABI v2：插件只负责注册反射类型，不导出场景工厂、不搭建场景
    auto* getABI   = reinterpret_cast<GetABIVersionFn>(getSymbol(handle, "GetPluginABIVersion"));
    auto* getName  = reinterpret_cast<GetNameFn>(getSymbol(handle, "GetPluginName"));
    auto* getVer   = reinterpret_cast<GetVersionFn>(getSymbol(handle, "GetPluginVersion"));
    auto* regTypes = reinterpret_cast<RegisterTypesFn>(getSymbol(handle, "RegisterPluginTypes"));

    if (!getABI || !getName || !getVer || !regTypes) {
        setLoadError(fmt::format("插件 {} 缺少必需导出函数（GetPluginABIVersion/GetPluginName/GetPluginVersion/RegisterPluginTypes）", path));
        freeLibrary(handle);
        return false;
    }

    // ABI 版本检查
    plugin.abiVersion = getABI();
    if (plugin.abiVersion != kAbiVersion) {
        setLoadError(fmt::format("插件 {} ABI 版本不匹配：{}（期望 {}）——请用当前引擎 SDK 重新构建脚本", path, plugin.abiVersion, kAbiVersion));
        freeLibrary(handle);
        return false;
    }

    plugin.name          = getName();
    plugin.version       = getVer();
    plugin.registerTypes = regTypes;

    ST_CORE_INFO("[PluginManager] Loaded plugin '{}' v{} (ABI {}) from {}",
        plugin.name, plugin.version, plugin.abiVersion, path);

    m_plugins.push_back(std::move(plugin));
    return true;
}

// ── 从配置文件加载 ──────────────────────────────────────

void PluginManager::LoadFromConfig(const std::string& configPath) {
    g_lastLoadError.clear();   // P33：每次加载前重置，供编辑器检查本次加载是否失败

    std::ifstream file(configPath);
    if (!file.is_open()) {
        ST_CORE_ERROR("[PluginManager] Cannot open config file: {}", configPath);
        return;
    }

    nlohmann::json config;
    try {
        file >> config;
    } catch (const std::exception& e) {
        ST_CORE_ERROR("[PluginManager] Failed to parse config JSON: {}", e.what());
        return;
    }

    if (!config.contains("plugins") || !config["plugins"].is_array()) {
        // C# 项目的 config.json **按设计不写 plugins**（那是 C++ 插件的加载列表——
        // 托管程序集没有导出函数，塞进去会被当插件校验并报错；它走 scriptAssembly +
        // ShitScriptHost）。Editor 的 loadProjectConfig 与 Runtime 都对所有项目调
        // LoadFromConfig，因此这里对 C# 项目是正常状态，不是错误——否则每个 C# 项目
        // 一打开、每个导出的 C# 游戏一启动都会刷一条红字 ERROR。
        if (!config.value("scriptAssembly", std::string()).empty()) {
            ST_CORE_INFO("[PluginManager] C# 项目（scriptAssembly）：无 C++ 插件，跳过 plugins");
        } else {
            ST_CORE_ERROR("[PluginManager] Config missing 'plugins' array");
        }
        return;
    }

    for (const auto& entry : config["plugins"]) {
        if (!entry.is_object()) {
            ST_CORE_WARN("[PluginManager] Skipping non-object plugin entry");
            continue;
        }
        std::string path = entry.value("path", "");
        if (path.empty()) {
            ST_CORE_WARN("[PluginManager] Skipping plugin entry with empty path");
            continue;
        }
        // P14：相对 DLL 路径以 config.json 所在目录为基准（编辑器 CWD 不可控），
        // 绝对路径照原样使用。Runtime 的 config 与 exe 同目录，行为与旧版（按 CWD）一致。
        const std::filesystem::path dllPath(path);
        if (dllPath.is_relative()) {
            const std::filesystem::path configDir =
                std::filesystem::path(configPath).parent_path();
            if (!configDir.empty())
                path = (configDir / dllPath).lexically_normal().string();
        }
        loadPlugin(path);
    }
}

// ── 注册所有类型 ────────────────────────────────────────

void PluginManager::RegisterAllTypes() {
    for (auto& plugin : m_plugins) {
        if (plugin.registerTypes) {
            ST_CORE_INFO("[PluginManager] Registering types from plugin '{}'", plugin.name);
            // 标记注册来源，便于卸载时按插件清理（factory 位于 DLL 内）
            TypeRegistry::SetRegistrationSource(plugin.name);
            plugin.registerTypes();
        }
    }
    TypeRegistry::SetRegistrationSource("");
}

// ── 卸载所有插件 ────────────────────────────────────────

void PluginManager::UnloadAll() {
    for (auto& plugin : m_plugins) {
        // 先清理插件注册的反射类型：其 factory 分配在 DLL 堆上，
        // 必须在 FreeLibrary 之前注销，否则 TypeRegistry 持有悬垂 std::function
        if (!plugin.name.empty()) {
            size_t removed = TypeRegistry::UnregisterTypesBySource(plugin.name);
            if (removed > 0) {
                ST_CORE_INFO("[PluginManager] Unregistered {} reflected type(s) from plugin '{}'",
                    removed, plugin.name);
            }
        }
        if (plugin.handle) {
            ST_CORE_INFO("[PluginManager] Unloading plugin '{}'", plugin.name);
            freeLibrary(plugin.handle);
            plugin.handle = nullptr;
        }
    }
    m_plugins.clear();
}

} // namespace Shit
