#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Scripting/ScriptBridge.h"
#include "ShitEngine/Scripting/ManagedComponent.h"

#include "ShitEngine/Core/Log.h"
#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/Reflection/FieldCodec.h"
#include "ShitEngine/Reflection/TypeRegistry.h"
#include "ShitEngine/Scene/Scene.h"
#include "ShitEngine/Scene/SceneManager.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <utility>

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

namespace {

using json = nlohmann::json;

/// 计数器：脚本实例句柄由托管侧发，这里只做类型化转接，不生成
/// (`ShitScriptInstance` 是 `uint64_t`，托管侧保证非 0 且单调)

/// @brief 从描述符 JSON 里取字符串（缺键 → 空串；类型不符 → 空串）
///
/// **不抛异常**：JSON 来自宿主，版本漂移时可能缺键或被截断。
/// nlohmann 的 `.get<T>()` 在类型不符时会抛，而这条路径是注册流程，
/// 抛出去会让整个引擎初始化失败——只为一条描述符字段，不值得。
std::string JsonString(const json& obj, const char* key) {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_string()) return {};
    return it->get<std::string>();
}

int64_t JsonInt(const json& obj, const char* key, int64_t fallback) {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_number_integer()) return fallback;
    return it->get<int64_t>();
}

double JsonDouble(const json& obj, const char* key, double fallback) {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_number()) return fallback;
    return it->get<double>();
}

bool JsonBool(const json& obj, const char* key, bool fallback) {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

/// JSON 数值 → FieldKind（未知值降级 Unknown，**绝不**让宿主发来的坏数字
/// 变成"按 4 字节读写一个 24 字节容器"那种事故）
FieldKind ToFieldKind(int64_t raw) {
    if (raw < 0 || raw > 16) return FieldKind::Unknown;
    return static_cast<FieldKind>(raw);
}

AssetType ToAssetType(int64_t raw) {
    if (raw < 0 || raw > 7) return AssetType::None;
    return static_cast<AssetType>(raw);
}

} // namespace

// ══════════════════════════════════════════════════════════════════════════
// ScriptBridge
// ══════════════════════════════════════════════════════════════════════════

ScriptBridge& ScriptBridge::Get() {
    static ScriptBridge instance;
    return instance;
}

ScriptBridge::~ScriptBridge() {
    // 析构时若还持有宿主，先清类型再放 DLL —— 顺序与 Unload() 相同。
    // 这里**不能**依赖调用方记得调 Unload：进程退出路径有好几条
    //（Game::Destroy 之后、异常退出、测试夹具），漏一条就是悬垂委托。
    if (m_module) {
        unregisterManagedTypes();
        freeLibrary(m_module);
        m_module = nullptr;
    }
}

void ScriptBridge::setError(const std::string& msg) {
    m_lastError = msg;
    ST_CORE_ERROR("[ScriptBridge] {}", msg);
}

// ── 平台抽象（与 PluginManager 同一套语义）────────────────────────────

void* ScriptBridge::loadLibrary(const std::string& path) {
#ifdef _WIN32
    // 宽字符路径：非 ASCII 目录下 LoadLibraryA 会解码失败
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    std::wstring wpath(size_t(wlen > 0 ? wlen : 1), L'\0');
    if (wlen > 0)
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), wlen);
    HMODULE h = LoadLibraryExW(wpath.c_str(), nullptr,
                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!h && ::GetLastError() == ERROR_INVALID_PARAMETER) {
        h = LoadLibraryW(wpath.c_str());   // 老系统不支持搜索标志
    }
    return reinterpret_cast<void*>(h);
#else
    return dlopen(path.c_str(), RTLD_LAZY);
#endif
}

void ScriptBridge::freeLibrary(void* handle) {
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

void* ScriptBridge::getSymbol(void* handle, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}

// ── 取函数表 ──────────────────────────────────────────────────────────

bool ScriptBridge::acquireApi() {
    using CreateApiFn = const ShitScriptHostApi* (*)(uint32_t);

    auto* createApi = reinterpret_cast<CreateApiFn>(getSymbol(m_module, "Shit_CreateScriptHostApi"));
    if (!createApi) {
        setError(fmt::format(
            "ShitScriptHost.dll 缺少导出函数 Shit_CreateScriptHostApi（{}）——"
            "请确认 DLL 与引擎同一版本构建", m_hostPath));
        return false;
    }

    m_api = createApi(SHIT_SCRIPT_HOST_ABI_VERSION);
    if (!m_api) {
        // 这是**正常的**一种结果：无 .NET 运行时 / 程序集缺失 / CLR 起不来。
        // 用 WARN 而不是 ERROR：纯 C++ 项目不该看到一行红字。
        ST_CORE_WARN("[ScriptBridge] 脚本宿主未能启动（无 .NET 运行时或程序集缺失）——"
                     "C# 脚本功能不可用，引擎与 C++ 插件照常工作");
        return false;
    }

    // structSize / abiVersion 是表的前两个成员，先验它俩再碰后面的成员。
    // 旧宿主 + 新引擎时，后面可能少几个函数指针；这里只做记录性校验。
    if (m_api->abiVersion != SHIT_SCRIPT_HOST_ABI_VERSION) {
        ST_CORE_INFO("[ScriptBridge] 脚本宿主 ABI 版本 {}（引擎期望 {}）——"
                     "按 structSize 交集使用", m_api->abiVersion, SHIT_SCRIPT_HOST_ABI_VERSION);
    }

    // 必备成员判空：structSize 认不出来时，后面的偏移全是猜的。
    // 这里只检查**最早的那批**（Host_IsReady / GetTypeCount / GetTypeDescriptor /
    // CreateInstance / DestroyInstance / Script_Invoke），那是最小可用集。
    if (!m_api->Host_IsReady || !m_api->Host_GetTypeCount || !m_api->Host_GetTypeDescriptor ||
        !m_api->Host_CreateInstance || !m_api->Host_DestroyInstance || !m_api->Script_Invoke) {
        setError("脚本宿主函数表缺少必需成员（Host_IsReady / Host_GetTypeCount / "
                 "Host_GetTypeDescriptor / Host_CreateInstance / Host_DestroyInstance / Script_Invoke）");
        m_api = nullptr;
        return false;
    }

    if (!m_api->Host_IsReady()) {
        std::string detail;
        if (m_api->Host_GetLastError) {
            char buf[1024];
            const int32_t n = m_api->Host_GetLastError(buf, sizeof(buf));
            if (n > 0) detail = std::string(buf, size_t(n));
        }
        setError(fmt::format("脚本宿主已加载但未就绪{}", detail.empty() ? "" : ("：" + detail)));
        m_api = nullptr;
        return false;
    }

    return true;
}

// ── 加载 ──────────────────────────────────────────────────────────────

bool ScriptBridge::Load(const std::string& hostDllPath, const std::string& assemblyPath) {
    if (m_api) {
        // 已经加载过：幂等返回（重复启动 CLR 会失败）
        return true;
    }

    m_hostPath     = hostDllPath;
    m_assemblyPath = assemblyPath;
    m_lastError.clear();

    m_module = loadLibrary(hostDllPath);
    if (!m_module) {
#ifdef _WIN32
        const DWORD err = ::GetLastError();
        setError(fmt::format("加载脚本宿主失败 {}（GetLastError={}）", hostDllPath, err));
#else
        setError(fmt::format("加载脚本宿主失败 {}（dlerror={}）", hostDllPath, dlerror()));
#endif
        return false;
    }

    if (!acquireApi()) {
        // 宿主起不来：**释放 DLL**。留着它没有任何用处，而占着会让
        // "重试加载"（用户装完 .NET 后再开编辑器）永远走幂等分支。
        freeLibrary(m_module);
        m_module = nullptr;
        return false;
    }

    // 加载脚本程序集。
    //
    // **为什么必须显式调 Host_Reload 而不是指望宿主自己加载**：宿主 DLL 是
    // 通用的（它不知道引擎要跑哪个项目的脚本），启动时只能建一个空世界。
    // 程序集路径是**引擎**才知道的信息（来自项目 config），所以这条线必须
    // 由引擎主动传进去。早先尝试过用环境变量把路径塞给宿主，结果是
    // `Host_GetTypeCount()` 恒为 0 —— 引擎看着"加载成功"，实际上一个脚本
    // 类型都没有，症状是"脚本组件挂不上"且没有任何报错。
    //
    // 空路径是合法的：宿主就绪但没有脚本（纯 C++ 项目、或脚本还没构建）。
    if (!m_assemblyPath.empty()) {
        if (!m_api->Host_Reload) {
            setError("脚本宿主缺少 Host_Reload，无法加载脚本程序集");
            freeLibrary(m_module);
            m_module = nullptr;
            m_api = nullptr;
            return false;
        }
        if (!m_api->Host_Reload(m_assemblyPath.c_str())) {
            std::string detail;
            if (m_api->Host_GetLastError) {
                char buf[1024];
                const int32_t n = m_api->Host_GetLastError(buf, sizeof(buf));
                if (n > 0) detail = std::string(buf, size_t(n));
            }
            setError(fmt::format("加载脚本程序集失败 {}（{}）", m_assemblyPath,
                                 detail.empty() ? "无详细原因" : detail));
            freeLibrary(m_module);
            m_module = nullptr;
            m_api = nullptr;
            return false;
        }
    }

    if (!registerManagedTypes()) {
        freeLibrary(m_module);
        m_module = nullptr;
        m_api = nullptr;
        return false;
    }

    ST_CORE_INFO("[ScriptBridge] 托管脚本宿主就绪：已注册 {} 个脚本类型（程序集 {}）",
                 m_registeredNames.size(), assemblyPath.empty() ? "<自带>" : assemblyPath);
    return true;
}

// ── 注册托管类型 ──────────────────────────────────────────────────────

bool ScriptBridge::registerManagedTypes() {
    m_registeredNames.clear();
    if (!m_api) return false;

    const int32_t count = m_api->Host_GetTypeCount();
    if (count < 0) {
        setError("Host_GetTypeCount 返回负数（宿主内部状态损坏？）");
        return false;
    }
    if (count == 0) {
        ST_CORE_WARN("[ScriptBridge] 宿主导出 0 个脚本类型——"
                     "脚本程序集里没有带 [ScriptComponent] 的 ScriptBehaviour 派生类？");
        return true;   // 空程序集不是错误
    }

    // 标记注册来源：卸载/重载时按它批量清，绝不误删引擎内置类型
    TypeRegistry::SetRegistrationSource(kSourceTag);

    int32_t registered = 0;
    for (int32_t i = 0; i < count; ++i) {
        // 两趟协议：先问长度，再按长度取
        const int32_t need = m_api->Host_GetTypeDescriptor(i, nullptr, 0);
        if (need <= 0) {
            ST_CORE_WARN("[ScriptBridge] 第 {} 个脚本类型描述符长度为 0，跳过", i);
            continue;
        }
        std::string buf(size_t(need), '\0');
        // 容量须为 need + 1 才能容纳结尾 NUL；缓冲区多开一字节
        std::vector<char> raw(size_t(need) + 1, '\0');
        const int32_t got = m_api->Host_GetTypeDescriptor(i, raw.data(), uint32_t(raw.size()));
        if (got != need) {
            ST_CORE_WARN("[ScriptBridge] 第 {} 个脚本类型描述符读取不一致（期望 {} 实际 {}），跳过",
                         i, need, got);
            continue;
        }

        json desc;
        try {
            desc = json::parse(raw.data());
        } catch (const std::exception& e) {
            ST_CORE_WARN("[ScriptBridge] 第 {} 个脚本类型描述符不是合法 JSON（{}），跳过", i, e.what());
            continue;
        }
        if (!desc.is_object()) {
            ST_CORE_WARN("[ScriptBridge] 第 {} 个脚本类型描述符不是 JSON 对象，跳过", i);
            continue;
        }

        const std::string name = JsonString(desc, "name");
        if (name.empty()) {
            ST_CORE_WARN("[ScriptBridge] 第 {} 个脚本类型缺少 name，跳过", i);
            continue;
        }

        // ── 构造 TypeInfo ──
        //
        // size 用 sizeof(ManagedComponent)：托管数据不在这个对象里，这个数字
        // 只是个非零占位（`TypeInfo::size` 唯一被用到的地方是 `Create(memory)`
        // 的 placement new，而托管组件的 factory 不用它）。
        //
        // typeIndex 保持 `typeid(nullptr)`：托管类型**没有** C++ RTTI 身份，
        // 填一个假值会诱使 `TypeRegistry::Get(type_index)` 命中它。
        // 所有按 RTTI 查的地方都会正确落空，而按名/按 typeId 查的地方正常。
        const std::string qualifiedName = JsonString(desc, "qualifiedName");
        TypeInfoBuilder builder = qualifiedName.empty()
            ? ReflectType(name.c_str(), sizeof(ManagedComponent))
            : ReflectType(name.c_str(), sizeof(ManagedComponent), qualifiedName.c_str());

        // 反射基类链：脚本类在 C++ 侧统一由 ManagedComponent 代理（它继承 Behavior），
        // 而托管描述符只报脚本类自己的名字，**不会**替我们挂基类。必须显式挂到
        // "Behavior"（其 baseType 是 Component）上——Editor 的「Add Component」菜单
        // （Editor/componentmenu.h 的 isComponentDerived）与 ComponentRef 可赋值性
        // 检查（Editor/fieldwidgets.cpp 的 isAssignable）都是沿 baseType 链找基类的。
        // 不挂链的后果是静默的：脚本照常能跑，但**永远不会出现在 Add Component 菜单里**，
        // 也拖不进 ComponentRef<Behavior> 字段——而 preview.cpp 里"菜单多几个 C# 类型"
        // 的注释会变成谎话。不挂 "ManagedComponent"：它本身没有反射 TypeInfo
        //（只有 SHIT_REFLECT_BODY，没有 SHIT_REFLECT），Base("ManagedComponent") 解析不到。
        builder.Base("Behavior");

        // ── 字段（[Export] 成员）──
        auto membersIt = desc.find("members");
        if (membersIt != desc.end() && membersIt->is_array()) {
            for (const auto& m : *membersIt) {
                if (!m.is_object()) continue;
                const std::string fieldName = JsonString(m, "name");
                if (fieldName.empty()) continue;

                const FieldKind kind = ToFieldKind(JsonInt(m, "kind", 0));
                if (kind == FieldKind::Unknown) {
                    // 宿主报了个引擎不认识的 kind → 版本漂移。跳过它比按猜的
                    // 宽度读写安全一万倍（AUDIT.md S3 的原话）。
                    ST_CORE_WARN("[ScriptBridge] 脚本类型 {} 的成员 {} 有未知 FieldKind，跳过",
                                 name, fieldName);
                    continue;
                }

                // ── 访问器：**这就是托管字段接入引擎的全过程** ──
                //
                // `obj` 是 `ManagedComponent*`（引擎侧只认组件指针，不知道托管）。
                // 从它取实例句柄 → 经 C ABI 让宿主读写 JSON → 用 `FieldCodec`
                // 在 JSON 与 `FieldValue` 之间转换。
                //
                // 为什么 accessor 里要用 `ManagedComponent*` 反查实例，而不是把
                // 实例句柄捕获进闭包：`FieldInfo` 是**按类型**注册的，一份访问器
                // 服务该类型的所有实例。捕获实例句柄会让所有同类型组件共用
                // 一个实例——那是个"看起来能跑"的灾难。
                //
                // `kind` 被捕获（**不是**运行时重新推断）：JSON 形状推断不出
                // `String` 与 `AssetRef` 的区别（两者载荷相同、只差语义标签），
                // 也推断不出 `Int32` 与 `Int64`。注册时的 kind 是唯一权威来源。
                const std::string memberName = fieldName;
                const FieldKind   memberKind = kind;

                FieldReadFn read = [memberName, memberKind](const void* obj) -> FieldValue {
                    const auto* comp = static_cast<const ManagedComponent*>(obj);
                    if (!comp) return FieldValue{};
                    const ShitScriptInstance inst = comp->getScriptInstance();
                    const ShitScriptHostApi* api = ScriptBridge::Get().Api();
                    if (!api || !inst || !api->Script_ReadField) return FieldValue{};

                    const int32_t need = api->Script_ReadField(inst, memberName.c_str(), nullptr, 0);
                    if (need <= 0) return FieldValue{};
                    std::vector<char> buf(size_t(need) + 1, '\0');
                    if (api->Script_ReadField(inst, memberName.c_str(), buf.data(),
                                              uint32_t(buf.size())) != need) {
                        return FieldValue{};
                    }
                    try {
                        return FieldCodec::FromJson(memberKind, json::parse(buf.data()));
                    } catch (const std::exception&) {
                        // 宿主发来的 JSON 非法：返回 Unknown，调用方跳过该字段。
                        // **不抛**——这条路径在检查器每帧回读上，抛一次就是编辑器红屏。
                        return FieldValue{};
                    }
                };

                FieldWriteFn write = [memberName](void* obj, const FieldValue& value) -> bool {
                    auto* comp = static_cast<ManagedComponent*>(obj);
                    if (!comp) return false;

                    // FieldValue → JSON：走 FieldCodec，于是托管字段与原生字段
                    // **共用同一份编码规则**（这是 Phase 1.4 的统一，不是新写的）。
                    json j = FieldCodec::ToJson(value);
                    if (j.is_null()) return false;
                    std::string text = j.dump();

                    const ShitScriptInstance inst = comp->getScriptInstance();
                    const ShitScriptHostApi* api = ScriptBridge::Get().Api();
                    if (!api || !api->Script_WriteField) return false;

                    // ── 实例还没建：暂存，等实例建成后重放 ────────────────────
                    //
                    // 这是 `.scene` 反序列化的**正常路径**，不是异常分支：
                    // `Prefab::applyInternal` 的顺序是「建组件 → 写字段 →
                    // 挂载」，而托管实例在挂载后才创建。所以这里如果不暂存，
                    // 每个字段都会返回 false，Prefab 打一条 WARN，值直接丢。
                    //
                    // 返回 true 是**诚实的**：值确实被接收了（进队列），
                    // 只是延后落盘。返回 false 会让调用方以为失败并打印
                    // 「字段无法从 JSON 恢复」—— 那是误导，因为字段马上会恢复。
                    if (!inst) {
                        comp->queuePendingFieldWrite(memberName, std::move(text));
                        return true;
                    }

                    return api->Script_WriteField(inst, memberName.c_str(), text.c_str()) != 0;
                };

                builder.ManagedField(fieldName.c_str(), kind, std::move(read), std::move(write),
                                     std::string(FieldKindName(kind)).c_str());

                FieldInfo& field = builder.LastField();
                field.elementKind     = ToFieldKind(JsonInt(m, "elementKind", 0));
                field.elementTypeName = JsonString(m, "elementTypeName");
                field.refType         = JsonString(m, "refType");

                // ── 元数据（FieldMeta 单条）──
                FieldMeta meta;
                if (auto metaIt = m.find("meta"); metaIt != m.end() && metaIt->is_object()) {
                    const json& mm = *metaIt;
                    meta.displayName     = JsonString(mm, "displayName");
                    meta.tooltip         = JsonString(mm, "tooltip");
                    meta.range.min       = float(JsonDouble(mm, "min", 0.0));
                    meta.range.max       = float(JsonDouble(mm, "max", 0.0));
                    meta.step            = float(JsonDouble(mm, "step", 0.0));
                    meta.category        = JsonString(mm, "category");
                    meta.readOnly        = JsonBool(mm, "readOnly", false);
                    meta.serializeAlways = JsonBool(mm, "serializeAlways", false);
                    meta.unit            = JsonString(mm, "unit");
                    meta.assetType       = ToAssetType(JsonInt(mm, "assetType", 0));
                }
                field.meta.push_back(meta);
            }
        }

        TypeInfo managedInfo = builder.Finish();
        managedInfo.displayName = JsonString(desc, "displayName");
        managedInfo.category    = JsonString(desc, "category");
        TypeRegistry::Register(std::move(managedInfo));
        m_registeredNames.push_back(name);
        ++registered;
    }

    TypeRegistry::SetRegistrationSource("");

    // ── 装 factory ──
    //
    // 这是 `ReflectType(...).Register<T>()` 里 `Factory<T>()` 的托管对等物：
    // 原生类型能直接 `new T()`，托管类型只能问宿主要实例，而实例又必须挂在
    // 一个**真 C++ 对象**（`ManagedComponent`）上——所以 factory 产出的是代理，
    // 代理在自己的 `onCreate` 里再向宿主要托管实例。
    //
    // 为什么必须在 `Register` **之后**装：`TypeRegistry::Register` 会
    // `std::move(m_info)` 进仓储，此前拿到的 `TypeInfo*` 还没稳定。
    // 注册后按名取回稳定指针（`vector<unique_ptr>` 保证地址永久稳定，
    // 见 Phase 1.3），再装 factory。
    //
    // factory 捕获 **typeId 而不是名字**：热重载后同名类型拿回同一个 typeId
    // （`TypeRegistry` 的永久账本），而名字查表会重新走一遍索引；更重要的是
    // factory 在 `TypeInfo` 内部，捕获自己的名字等于让 `TypeInfo` 引用一个
    // 在热重载时会变动的键 —— typeId 是稳定值，名字不是。
    for (const std::string& typeName : m_registeredNames) {
        const TypeInfo* ti = TypeRegistry::Get(typeName);
        if (!ti) continue;
        const uint32_t scriptTypeId = ti->typeId;
        const_cast<TypeInfo*>(ti)->factory = [scriptTypeId](void* memory) -> void* {
            // memory != nullptr 表示 placement new：**不支持**。
            // 托管组件的构造要连宿主要实例，而 placement new 的语义是
            // "在给定地址上构造"——预分配缓冲区的大小是按 `TypeInfo::size`
            // 算的，而那是 `sizeof(ManagedComponent)` 的占位值。走这条路
            // 只会得到一个尺寸对不上（或干脆不该出现在堆上）的对象。
            // 返回 nullptr 让调用方按"无工厂"处理，比静默构造一个错的强。
            if (memory) return nullptr;
            return ScriptBridge::Get().CreateComponent(scriptTypeId);
        };
        ++registered;
    }

    return true;
}

void ScriptBridge::unregisterManagedTypes() {
    if (m_registeredNames.empty()) return;
    const size_t removed = TypeRegistry::UnregisterTypesBySource(kSourceTag);
    ST_CORE_INFO("[ScriptBridge] 已注销 {} 个托管脚本类型", removed);
    m_registeredNames.clear();
}

// ── 卸载 ──────────────────────────────────────────────────────────────

void ScriptBridge::Unload() {
    if (!m_module && !m_api) return;

    // 先清类型（TypeInfo 里的 std::function 指向宿主代码），再释放 DLL
    unregisterManagedTypes();

    m_api = nullptr;
    if (m_module) {
        freeLibrary(m_module);
        m_module = nullptr;
    }
    ST_CORE_INFO("[ScriptBridge] 脚本宿主已卸载");
}

// ── 组件工厂 ──────────────────────────────────────────────────────────

ManagedComponent* ScriptBridge::CreateComponent(uint32_t scriptTypeId) {
    if (!IsAvailable()) return nullptr;
    return new ManagedComponent(scriptTypeId);
}

// ── 热重载 ────────────────────────────────────────────────────────────

bool ScriptBridge::Reload(const std::string& newAssemblyPath) {
    if (!m_api) {
        setError("重载失败：脚本宿主未加载");
        return false;
    }
    if (!m_api->Host_Reload) {
        setError("重载失败：宿主函数表没有 Host_Reload（ABI 版本更旧？）");
        return false;
    }

    const std::string path = newAssemblyPath.empty() ? m_assemblyPath : newAssemblyPath;
    if (!m_api->Host_Reload(path.empty() ? nullptr : path.c_str())) {
        std::string detail;
        if (m_api->Host_GetLastError) {
            char buf[1024];
            const int32_t n = m_api->Host_GetLastError(buf, sizeof(buf));
            if (n > 0) detail = std::string(buf, size_t(n));
        }
        setError(fmt::format("热重载失败{}", detail.empty() ? "" : ("：" + detail)));
        return false;
    }

    // 重载后类型表全变了：先把旧的清掉，再按新宿主重新注册。
    // `UnregisterTypesBySource` 用的是 `kSourceTag`，而重载后的新类型
    // 也会带同一个标记，所以这里清的是"上一次注册的" —— 正确。
    unregisterManagedTypes();
    if (!registerManagedTypes()) {
        setError("热重载后重新注册托管类型失败");
        return false;
    }

    m_assemblyPath = path;
    ST_CORE_INFO("[ScriptBridge] 热重载完成：{} 个脚本类型", m_registeredNames.size());
    return true;
}

bool ScriptBridge::ReloadWithSceneBarrier(const std::string& newAssemblyPath) {
    Scene* scene = SceneManager::GetCurrentScene();

    // 阶段 1：卸载屏障 —— 所有 ManagedComponent 释放托管实例
    std::vector<ManagedComponent*> managed;
    if (scene) {
        for (GameObject* go : scene->collectGameObjects()) {
            if (!go) continue;
            go->forEachComponent([&managed](Component* comp) {
                if (auto* mc = dynamic_cast<ManagedComponent*>(comp)) {
                    managed.push_back(mc);
                }
            });
        }
    }
    // 阶段 1 之前：捕获 [Export] 字段值。新实例是 C# 里写的默认值 —— 不捕获的话
    // 一次 Ctrl+B / 播放 触发的热重载就把检查器 / 场景里改过的字段全部打回默认
    // （真机 Editor E2E 实测：Speed=123 → 200）。
    //
    // 借用「实例未就绪时写入入队、重建后重放」的现成机制：先把当前值转成 JSON
    // 放进 m_pendingWrites（releaseScriptForReload 不会清空它），随后
    // rebuildScriptAfterReload → ensureScriptInstance 在返回前自动重放 ——
    // 发生在 OnStart 之前。字段按名匹配：改了名 / 删掉的字段新类型里没有，
    // 重放时 Script_WriteField 返回 false 并打 WARN，不影响其余字段。
    size_t capturedFields = 0;
    for (ManagedComponent* mc : managed) {
        if (!mc) continue;
        const TypeInfo* ti = mc->getTypeInfo();
        if (!ti) continue;
        for (const auto& field : ti->fields) {
            if (!FieldCodec::ShouldSerialize(field)) continue;   // 与 .scene / Prefab 同一条口径
            const json v = FieldCodec::ToJson(field, mc);
            if (v.is_null()) continue;
            mc->queuePendingFieldWrite(field.name, v.dump());
            ++capturedFields;
        }
    }
    if (capturedFields > 0) {
        ST_CORE_INFO("[ScriptBridge] 热重载：已捕获 {} 个托管字段值，重建实例后恢复", capturedFields);
    }

    for (ManagedComponent* mc : managed) {
        if (mc) mc->releaseScriptForReload();
    }
    ST_CORE_INFO("[ScriptBridge] 热重载屏障：已释放 {} 个托管脚本实例", managed.size());

    // 阶段 2：卸载/重载程序集 + 重建类型表
    if (!Reload(newAssemblyPath)) {
        return false;
    }

    // 阶段 3：重建实例（钩子置回未启动，于是 OnStart 会重新跑）
    size_t rebuilt = 0;
    for (ManagedComponent* mc : managed) {
        if (!mc) continue;
        if (mc->rebuildScriptAfterReload()) ++rebuilt;
    }
    ST_CORE_INFO("[ScriptBridge] 热重载完成：已重建 {} / {} 个托管脚本实例", rebuilt, managed.size());
    return true;
}

} // namespace Shit
