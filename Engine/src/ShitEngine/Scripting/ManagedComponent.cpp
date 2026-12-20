#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Scripting/ManagedComponent.h"

#include "ShitEngine/Core/Log.h"
#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/Reflection/TypeRegistry.h"
#include "ShitEngine/Scripting/ScriptBridge.h"

namespace Shit {

ManagedComponent::ManagedComponent(uint32_t scriptTypeId)
    : m_scriptTypeId(scriptTypeId) {
}

ManagedComponent::~ManagedComponent() {
    // **析构里必须释放托管实例**：`GCHandle` 是强引用，不释放会让 C# 对象
    // 永远活着（连同它的字段、闭包、事件订阅）。ALC 卸载时更严重——一个
    // 未释放的 GCHandle 会钉死整个程序集，热重载几次后内存持续增长
    //（`ARCHITECTURE_ROADMAP.md` 附录「ALC 卸载不彻底」）。
    //
    // 注意这里**不调 `OnDestroy` 钩子**：正常路径下 `onDestroy()` 已经调过了
    //（GameObject 移除组件时先 onDetach 再 onDestroy，最后才析构）。若走到
    // 这里时还没调过，说明是异常路径（引擎先被销毁），此时托管侧可能已经
    // 不存在了——`Host_DestroyInstance` 对失效句柄是静默 no-op，安全。
    if (m_script) {
        if (const ShitScriptHostApi* api = ScriptBridge::Get().Api()) {
            if (api->Host_DestroyInstance) api->Host_DestroyInstance(m_script);
        }
        m_script = 0;
    }
}

const TypeInfo* ManagedComponent::getTypeInfo() const {
    // 用 `m_typeId`（`GameObject` 挂载时写入的稳定 ID），而不是 `m_scriptTypeId`。
    //
    // 两者正常情况相等，但有一个关键差异：`m_typeId` 是 `GameObject` 在挂载
    // 那一刻通过 `ComponentTypeIdOf()` 算出来的——它已经处理了"类型未注册时
    // 惰性分配"的兜底。用它保证本方法返回的类型与 `m_components` 的键**必定
    // 一致**；若返回别的类型，`removeComponentById(getTypeId())` 就会找不到
    // 自己（组件移不掉，但也没人报错）。
    //
    // 每次现查而不是缓存 `TypeInfo*`：热重载会注销旧 `TypeInfo` 并注册新的
    //（地址不同），缓存指针会悬垂。现查是 O(1) 哈希，相对跨语言调用的开销
    // 可忽略（见 3.5 的说明）。
    if (const TypeInfo* ti = TypeRegistry::GetById(getTypeId())) return ti;
    // 兜底：`m_typeId` 尚未写入（组件刚构造、还没挂载）或类型已注销（宿主卸载中）
    if (uint32_t scriptId = m_scriptTypeId) return TypeRegistry::GetById(scriptId);
    return nullptr;
}

std::string ManagedComponent::getScriptTypeName() const {
    if (const TypeInfo* ti = TypeRegistry::GetById(m_scriptTypeId)) return ti->name;
    return {};
}

// ── 实例创建 ──────────────────────────────────────────────────────────

bool ManagedComponent::ensureScriptInstance() {
    if (m_script) return true;

    const ShitScriptHostApi* api = ScriptBridge::Get().Api();
    if (!api || !api->Host_CreateInstance) {
        if (!m_reportedMissing) {
            m_reportedMissing = true;
            ST_CORE_ERROR("[ManagedComponent] 脚本宿主不可用，无法为脚本类型 {} 创建实例",
                          m_scriptTypeId);
        }
        return false;
    }

    // owner 与 uuid 都必须就绪：托管侧 `Component.Owner` / `Component.Uuid`
    // 直接读这两个值。`onCreate` 里引擎还没把本组件写进场景 uuid 索引，
    // 因此那一刻托管侧 `IsValid` 为假——这是刻意的顺序（见
    // `ShitScriptHostApi.h` 的 `Host_CreateInstance` 说明），不是 bug。
    const uint64_t componentUuid = getUuid();
    GameObject* owner = getOwner();
    const uint64_t ownerHandle = owner ? owner->getUuid() : 0;

    // 类型下标：宿主按**枚举下标**寻址类型。这里不能用 typeId 当下标
    //（那是引擎的编号空间，与宿主的枚举顺序无关）。按名反查一次：
    // 名字是两边唯一的公共键。
    const std::string typeName = getScriptTypeName();
    if (typeName.empty()) {
        ST_CORE_ERROR("[ManagedComponent] 脚本类型 {} 未注册（热重载后宿主未重建？）", m_scriptTypeId);
        return false;
    }

    int32_t typeIndex = -1;
    const int32_t count = api->Host_GetTypeCount ? api->Host_GetTypeCount() : 0;
    for (int32_t i = 0; i < count; ++i) {
        if (!api->Host_GetTypeDescriptor) break;
        const int32_t need = api->Host_GetTypeDescriptor(i, nullptr, 0);
        if (need <= 0) continue;
        std::vector<char> buf(size_t(need) + 1, '\0');
        if (api->Host_GetTypeDescriptor(i, buf.data(), uint32_t(buf.size())) != need) continue;

        // 只解析 name 一个键：完整的描述符很小但这条路径在组件创建时走，
        // 而 nlohmann 的解析是按需的——这里图的是"少写一份解析"，
        // 不是性能（几百字节的 JSON 在组件创建频率下可忽略）。
        try {
            const auto desc = nlohmann::json::parse(buf.data());
            if (desc.is_object() && desc.value("name", std::string()) == typeName) {
                typeIndex = i;
                break;
            }
        } catch (const std::exception&) {
            continue;   // 坏描述符跳过（ScriptBridge 注册时已报过一次）
        }
    }

    if (typeIndex < 0) {
        ST_CORE_ERROR("[ManagedComponent] 宿主里找不到脚本类型 {}（描述符与注册表不一致）", typeName);
        return false;
    }

    m_script = api->Host_CreateInstance(typeIndex, componentUuid, ownerHandle);
    if (!m_script) {
        std::string detail;
        if (api->Host_GetLastError) {
            char buf[1024];
            const int32_t n = api->Host_GetLastError(buf, sizeof(buf));
            if (n > 0) detail = std::string(buf, size_t(n));
        }
        ST_CORE_ERROR("[ManagedComponent] 创建脚本实例失败：{}（{}）", typeName,
                      detail.empty() ? "无详细原因" : detail);
        return false;
    }

    // ── 重放挂载前暂存的字段写入 ──────────────────────────────────────────
    //
    // 实例刚建好，C# 侧此刻全是 C# 里写的默认值。`.scene` 里存的值必须
    // 现在补进去，否则"保存场景 → 重开 → 字段变回默认值"。
    //
    // 这一步**必须在返回前做完**，不能延到 onAttach/OnStart：
    // `OnStart` 是用户代码，它会读这些字段。若 OnStart 先跑、字段后补，
    // 用户看到的是默认值，逻辑按默认值走了一遍 —— 比直接丢字段更难查。
    if (!m_pendingWrites.empty() && api->Script_WriteField) {
        for (const auto& [fieldName, jsonText] : m_pendingWrites) {
            if (!api->Script_WriteField(m_script, fieldName.c_str(), jsonText.c_str())) {
                ST_CORE_WARN("[ManagedComponent] 重放字段 {} 失败（脚本类型 {}）",
                             fieldName, typeName);
            }
        }
        m_pendingWrites.clear();
    }

    return true;
}

void ManagedComponent::queuePendingFieldWrite(std::string fieldName, std::string jsonValue) {
    // 同名覆盖而不是追加：`.scene` 里同一字段不该出现两次，但热重载路径
    // 可能重复排队（旧代码排过一次、新代码又排一次）。保留最后一次的值
    // 语义上等价，而追加会让重放多一次无谓的写入。
    for (auto& [name, value] : m_pendingWrites) {
        if (name == fieldName) {
            value = std::move(jsonValue);
            return;
        }
    }
    m_pendingWrites.emplace_back(std::move(fieldName), std::move(jsonValue));
}

// ── 钩子转发 ──────────────────────────────────────────────────────────

void ManagedComponent::invoke(int32_t hook, float number, uint64_t other, const char* text) {
    // 懒创建：第一次钩子调用时才建托管实例。
    //
    // 为什么不放在 `onCreate` 里无条件建：`onCreate` 时组件还没进场景 uuid 索引，
    // 托管侧的 `IsValid` 会为假，诱使脚本在 `OnCreate` 里访问场景。让第一个
    // 真正需要它的钩子（通常是 `onAttach`，此时索引已建立）来建，托管侧
    // 从第一行用户代码起看到的状态就是一致的。
    if (!m_script && !ensureScriptInstance()) return;

    const ShitScriptHostApi* api = ScriptBridge::Get().Api();
    if (!api || !api->Script_Invoke) return;

    // **异常不在此处处理**：托管侧所有钩子都经 `ScriptDispatcher.Invoke` 包裹，
    // 异常转成带堆栈的日志，绝不会穿透回来（跨 P/Invoke 抛异常 = 进程崩溃）。
    // 因此这里没有 try/catch，也没有返回值——引擎看不到托管异常，也不需要看。
    api->Script_Invoke(m_script, hook, number, other, text);
}

// `onCreate` 刻意**不**建托管实例（见 invoke 的说明），但基类要做它自己的事
void ManagedComponent::onCreate() {
    Behavior::onCreate();   // 基类把 Behavior 登记进 BehaviorSystem
}

void ManagedComponent::onAttach() {
    Behavior::onAttach();
    invoke(SHIT_HOOK_ATTACH);
}

void ManagedComponent::onStart() {
    Behavior::onStart();    // 基类置 m_isStarted（BehaviorSystem 据此不再重复调用）
    invoke(SHIT_HOOK_START);
}

void ManagedComponent::onFixedUpdate(float fixedDt) {
    Behavior::onFixedUpdate(fixedDt);
    invoke(SHIT_HOOK_FIXED_UPDATE, fixedDt);
}

void ManagedComponent::onUpdate() {
    Behavior::onUpdate();
    invoke(SHIT_HOOK_UPDATE);
}

// 碰撞钩子的 `other` 参数：托管侧要的是**对象句柄**，不是指针。
// 用 `GameObject::getUuid()` 转换——与 C ABI 的 `ShitGameObject` 是同一个值，
// 于是托管侧拿到它就能直接构造 `new GameObject(handle)`。
void ManagedComponent::onCollisionEnter(GameObject* other) {
    Behavior::onCollisionEnter(other);
    invoke(SHIT_HOOK_COLLISION_ENTER, 0.0f, other ? other->getUuid() : 0);
}

void ManagedComponent::onCollisionStay(GameObject* other) {
    Behavior::onCollisionStay(other);
    invoke(SHIT_HOOK_COLLISION_STAY, 0.0f, other ? other->getUuid() : 0);
}

void ManagedComponent::onCollisionExit(GameObject* other) {
    Behavior::onCollisionExit(other);
    invoke(SHIT_HOOK_COLLISION_EXIT, 0.0f, other ? other->getUuid() : 0);
}

void ManagedComponent::onDetach() {
    invoke(SHIT_HOOK_DETACH);
    Behavior::onDetach();
}

void ManagedComponent::onDestroy() {
    invoke(SHIT_HOOK_DESTROY);
    Behavior::onDestroy();

    // 钩子跑完就释放托管实例：**不能等析构**。
    //
    // 析构时机由 `unique_ptr` 决定，而 `onDestroy` 是语义上的"我给的最后机会"。
    // 两者之间可能隔着很长一段（场景销毁时的批量清理），期间 C# 对象仍被
    // GCHandle 强引用着、`IsValid` 却已经为假——脚本若在这段窗口里被别处
    // 访问（例如同一帧稍后的另一个脚本持有它的引用），会看到一个"活着但无效"
    // 的怪状态。这里释放后 `Script_IsAlive` 立刻返回假，语义干净。
    if (m_script) {
        if (const ShitScriptHostApi* api = ScriptBridge::Get().Api()) {
            if (api->Host_DestroyInstance) api->Host_DestroyInstance(m_script);
        }
        m_script = 0;
    }
}

void ManagedComponent::onAfterDeserialize() {
    Behavior::onAfterDeserialize();
    // 反序列化发生在**挂载前**（`Prefab::apply` 先写字段再 addComponentInstance），
    // 此时托管实例还没建。所以这里如果实例存在才转发；不存在就等第一个真实
    // 钩子建好实例后由宿主侧自己按需处理。
    //
    // 为什么不在这里强制建实例：`OnAfterDeserialize` 的用途是"重建直写字段
    // 绕过 setter 导致失效的引擎状态"，而字段值已经在 `.scene` 里、等实例
    // 建好时一次性写入即可（宿主在 `Host_CreateInstance` 里就该做完这件事）。
    if (m_script) invoke(SHIT_HOOK_AFTER_DESERIALIZE);
}

void ManagedComponent::onFieldChanged(const std::string& fieldName) {
    Behavior::onFieldChanged(fieldName);
    invoke(SHIT_HOOK_FIELD_CHANGED, 0.0f, 0, fieldName.c_str());
}

// ── 热重载 ────────────────────────────────────────────────────────────

void ManagedComponent::releaseScriptForReload() {
    if (!m_script) return;
    if (const ShitScriptHostApi* api = ScriptBridge::Get().Api()) {
        if (api->Host_DestroyInstance) api->Host_DestroyInstance(m_script);
    }
    m_script = 0;
    // 钩子状态一并复位：重载后脚本是新代码，`OnStart` 必须重新跑一遍
    //（与 `BehaviorSystem::resetAllBehaviors()` 的语义对齐）。
    setStarted(false);
    m_reportedMissing = false;
}

bool ManagedComponent::rebuildScriptAfterReload() {
    // 旧实例已在屏障阶段释放；这里只是按新的类型表重建。
    // `m_scriptTypeId` 不重置：同名类型在热重载后拿回**同一个** typeId
    //（`TypeRegistry` 的永久账本），所以这个 ID 仍然指向新注册的 `TypeInfo`。
    return ensureScriptInstance();
}

} // namespace Shit
