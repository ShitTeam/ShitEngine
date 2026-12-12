/* ══════════════════════════════════════════════════════════════════════════
 * ShitScriptHost 原生 shim —— 阶段 3.1
 *
 * ┌─ 这个文件的全部职责 ────────────────────────────────────────────────────┐
 * │ 1. 用 nethost 找到 hostfxr，boot CoreCLR；                              │
 * │ 2. 加载托管程序集 `ShitScriptHost.Managed.dll`；                       │
 * │ 3. 取到它的 `Bootstrap` 函数（[UnmanagedCallersOnly] 静态方法）；       │
 * │ 4. 转发 `Shit_CreateScriptHostApi` 到它，并把结果返回给引擎。           │
 * │                                                                      │
 * │ **它不含任何宿主逻辑。** 类型扫描、实例管理、钩子派发、字段读写、
 * │ 热重载 —— 全在托管侧。这一层刻意薄到可以一眼看完，因为它是唯一
 * │ "错了就整个进程起不来"的地方（CLR boot 失败、路径不对、版本不匹配），
 * │ 而那种错误最难调试（没有托管栈可看）。
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 为什么用 nethost 而不是自己 LoadLibrary("hostfxr.dll") ────────────────┐
 * │ 手写这条路要处理：                                                      │
 * │   - 找 dotnet 根目录（环境变量 / 注册表 / PATH / 默认安装位置）；        │
 * │   - 挑 hostfxr 版本（多个版本并存时要选兼容的）；                       │
 * │   - 读 `.runtimeconfig.json` 解析框架版本；                            │
 * │   - 组装 hostfxr 的参数（argc/argv 的约定很绕）。                       │
 * │ nethost 就是官方把这四件事封好的库，且随 SDK 分发。自己写一遍只会得到  │
 * │ 一个"在我机器上能跑"的版本 —— 用户换了 .NET 版本就崩。                  │
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * 线程模型：`Shit_CreateScriptHostApi` 由引擎在主线程调用一次（首次加载时）。
 * 之后所有跨语言调用都经托管侧的线程断言，本层不参与。
 */

#include "ShitEngine/CApi/ShitScriptHostApi.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#ifdef _WIN32
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <Windows.h>
#endif

// nethost：找 hostfxr 并启动它
#include <nethost.h>
#include <hostfxr.h>
#include <coreclr_delegates.h>

namespace {

    /// hostfxr 的各个函数指针（boot 阶段用完即可丢弃）
    struct HostFxr {
        hostfxr_initialize_for_runtime_config_fn init_for_config = nullptr;
        hostfxr_get_runtime_delegate_fn          get_delegate    = nullptr;
        hostfxr_close_fn                         close           = nullptr;
    };

    /// 托管 `Bootstrap` 的签名：`IntPtr Bootstrap(uint requestedAbiVersion)`
    using BootstrapFn = const ShitScriptHostApi* (*)(uint32_t);

    /// 缓存：引擎可能重复调用 `Shit_CreateScriptHostApi`（幂等要求）
    struct HostState {
        bool                     attempted = false;   ///< 已尝试过 boot（无论成败）
        const ShitScriptHostApi* api       = nullptr; ///< 成功时的表
        std::string              error;               ///< 失败原因（诊断用）
    };

    HostState& state() {
        static HostState s;
        return s;
    }

    /// 本 DLL 所在目录（托管程序集与 .runtimeconfig.json 都在这里）
    std::string moduleDirectory() {
#ifdef _WIN32
        HMODULE self = nullptr;
        // GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS：拿"本模块"的句柄。
        // 不能用 GetModuleHandle(nullptr)（那是 exe），因为托管程序集是
        // 放在**本 DLL 旁边**，而不是 exe 旁边。
        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&moduleDirectory), &self)) {
            return ".";
        }
        wchar_t buf[MAX_PATH] = {};
        const DWORD len = GetModuleFileNameW(self, buf, MAX_PATH);
        if (len == 0) return ".";
        std::filesystem::path p(buf);
        return p.parent_path().string();
#else
        // Linux/macOS：dladdr 拿本模块路径
        return ".";
#endif
    }

    /// 把 std::string（UTF-8）转成 hostfxr 要的 char_t
#ifdef _WIN32
    std::wstring toCharT(const std::string& utf8) {
        if (utf8.empty()) return {};
        const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
        if (len <= 0) return {};
        std::wstring out(static_cast<size_t>(len - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, out.data(), len);
        return out;
    }
#else
    std::string toCharT(const std::string& utf8) { return utf8; }
#endif

    /// 错误信息回调：把 hostfxr 的诊断转进我们的 error 字段
    void errorWriter(const char_t* message) {
        if (!message) return;
#ifdef _WIN32
        // hostfxr 给的是宽字符
        const int len = WideCharToMultiByte(CP_UTF8, 0, message, -1, nullptr, 0, nullptr, nullptr);
        if (len > 0) {
            std::string utf8(static_cast<size_t>(len - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, message, -1, utf8.data(), len, nullptr, nullptr);
            state().error += utf8;
        }
#else
        state().error += message;
#endif
        state().error += "\n";
    }

    /// 找 hostfxr 路径并加载它
    bool loadHostFxr(void*& outModule, HostFxr& outFxr) {
        char_t buffer[4096];
        size_t size = sizeof(buffer);
        const int rc = get_hostfxr_path(buffer, &size, nullptr);
        if (rc != 0) {
            state().error = "get_hostfxr_path 失败（.NET 运行时未安装？rc=" +
                            std::to_string(rc) + "）";
            return false;
        }

#ifdef _WIN32
        HMODULE mod = LoadLibraryW(buffer);
        if (!mod) {
            state().error = "加载 hostfxr.dll 失败";
            return false;
        }
        auto get = [mod](const char* name) -> void* {
            return reinterpret_cast<void*>(GetProcAddress(mod, name));
        };
#else
        void* mod = dlopen(buffer, RTLD_LAZY);
        if (!mod) {
            state().error = "加载 hostfxr 失败";
            return false;
        }
        auto get = [mod](const char* name) -> void* {
            return dlsym(mod, name);
        };
#endif

        outModule = mod;
        outFxr.init_for_config =
            reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(
                get("hostfxr_initialize_for_runtime_config"));
        outFxr.get_delegate =
            reinterpret_cast<hostfxr_get_runtime_delegate_fn>(
                get("hostfxr_get_runtime_delegate"));
        outFxr.close =
            reinterpret_cast<hostfxr_close_fn>(get("hostfxr_close"));

        if (!outFxr.init_for_config || !outFxr.get_delegate || !outFxr.close) {
            state().error = "hostfxr 缺少必需导出（initialize_for_runtime_config / get_runtime_delegate / close）";
            return false;
        }
        return true;
    }

    /// 真正的 boot 流程
    bool bootManaged(const std::string& dir) {
        void* hostfxrModule = nullptr;
        HostFxr fxr;
        if (!loadHostFxr(hostfxrModule, fxr)) return false;

        // 托管程序集与它的 runtimeconfig 必须同名同目录
        const std::string assemblyPath = dir + "/ShitScriptHost.Managed.dll";
        const std::string configPath   = dir + "/ShitScriptHost.Managed.runtimeconfig.json";

        if (!std::filesystem::exists(assemblyPath)) {
            state().error = "找不到托管程序集：" + assemblyPath;
            return false;
        }
        if (!std::filesystem::exists(configPath)) {
            state().error = "找不到 runtimeconfig：" + configPath;
            return false;
        }

        hostfxr_set_error_writer_fn setWriter =
            reinterpret_cast<hostfxr_set_error_writer_fn>(
#ifdef _WIN32
                GetProcAddress(reinterpret_cast<HMODULE>(hostfxrModule), "hostfxr_set_error_writer")
#else
                dlsym(hostfxrModule, "hostfxr_set_error_writer")
#endif
            );
        if (setWriter) setWriter(errorWriter);

        // ① 初始化 host 上下文（不加载运行时，只解析框架版本）
        hostfxr_handle ctx = nullptr;
        const auto cfg = toCharT(configPath);
        int rc = fxr.init_for_config(cfg.c_str(), nullptr, &ctx);
        if (rc != 0 || !ctx) {
            state().error += "hostfxr_initialize_for_runtime_config 失败（rc=" + std::to_string(rc) + "）";
            return false;
        }

        // ② 取 load_assembly_and_get_function_pointer 委托
        void* loadAssembly = nullptr;
        rc = fxr.get_delegate(ctx, hdt_load_assembly_and_get_function_pointer, &loadAssembly);
        if (rc != 0 || !loadAssembly) {
            state().error += "取 load_assembly_and_get_function_pointer 失败（rc=" + std::to_string(rc) + "）";
            fxr.close(ctx);
            return false;
        }

        // ③ 加载托管程序集并取 Bootstrap 的函数指针
        //
        // 关键点：`UNMANAGEDCALLERSONLY_METHOD` 表示目标方法带
        // [UnmanagedCallersOnly] —— 这样拿到的是**可直接从原生调用的**静态
        // 函数指针，没有委托生命周期问题（见 AbiExports 的说明）。
        auto loadAndGet = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(loadAssembly);

        const auto asmPath = toCharT(assemblyPath);
        const auto typeName = toCharT("ShitEngine.Hosting.AbiExports, ShitScriptHost.Managed");
        const auto methodName = toCharT("Bootstrap");

        void* bootstrapPtr = nullptr;
        rc = loadAndGet(asmPath.c_str(), typeName.c_str(), methodName.c_str(),
                        UNMANAGEDCALLERSONLY_METHOD, nullptr, &bootstrapPtr);
        if (rc != 0 || !bootstrapPtr) {
            state().error += "取托管 Bootstrap 失败（rc=" + std::to_string(rc) + "）";
            fxr.close(ctx);
            return false;
        }

        // ④ 调它 —— 从这里开始逻辑全在托管侧
        auto bootstrap = reinterpret_cast<BootstrapFn>(bootstrapPtr);
        state().api = bootstrap(SHIT_SCRIPT_HOST_ABI_VERSION);

        fxr.close(ctx);

        if (!state().api) {
            state().error += "托管 Bootstrap 返回空表（引擎函数表不可用？）";
            return false;
        }
        return true;
    }

} // namespace

/* ══════════════════════════════════════════════════════════════════════════
 * 导出入口
 * ══════════════════════════════════════════════════════════════════════════ */

SHIT_SCRIPT_HOST_CAPI const ShitScriptHostApi* SHIT_SCRIPT_HOST_CALL
Shit_CreateScriptHostApi(uint32_t requestedAbiVersion) {
    HostState& s = state();

    // 幂等：引擎可能重复调用（ScriptBridge 的重试路径）。重复 boot CLR
    // 会返回 HostInvalidState，因此成功/失败都记住，不重试。
    if (s.attempted) return s.api;
    s.attempted = true;

    if (requestedAbiVersion != SHIT_SCRIPT_HOST_ABI_VERSION) {
        // 只记录不拒绝（与 Shit_GetApi 同策略：只追加的改动是兼容的）
        std::fprintf(stderr,
                     "[ShitScriptHost] ABI 版本 %u（引擎期望 %u）——按 structSize 交集使用\n",
                     requestedAbiVersion, SHIT_SCRIPT_HOST_ABI_VERSION);
    }

    const std::string dir = moduleDirectory();

    // 程序集路径**不在这里传**：宿主启动时只建世界，引擎随后用
    // `Host_Reload(path)` 显式告知要跑哪个项目的脚本。
    // 早先试过用环境变量隐式传递，结果类型数恒为 0 且无任何报错 ——
    // 隐式通道在"引擎明明知道这个路径"的场景里是错的。
    if (!bootManaged(dir)) {
        std::fprintf(stderr, "[ShitScriptHost] 启动失败：%s\n", s.error.c_str());
        return nullptr;
    }

    std::fprintf(stderr, "[ShitScriptHost] 已启动（托管宿主就绪）\n");
    return s.api;
}
