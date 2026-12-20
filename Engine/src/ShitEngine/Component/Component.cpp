#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Component/Component.h"

#include "ShitEngine/Reflection/TypeRegistry.h"

#include <chrono>
#include <random>

namespace Shit {

namespace {
/// 进程级 UUID 生成器（random_device + 时间播种，避免每次构造组件都重播种）
std::mt19937_64& uuidRng() {
    static std::mt19937_64 rng = [] {
        std::random_device rd;
        std::seed_seq seq{
            rd(), rd(), rd(), rd(),
            static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count())
        };
        return std::mt19937_64(seq);   // 注意：mt19937_64 的 seed_seq 构造要求非 const 左值
    }();
    return rng;
}
} // namespace

uint64_t GenerateComponentUuid() {
    uint64_t uuid = 0;
    while (uuid == 0) uuid = uuidRng()();  // 0 保留为空引用
    return uuid;
}

Component::Component() : m_uuid(GenerateComponentUuid()) {}

const TypeInfo* Component::getTypeInfo() const {
    // 默认实现：按动态类型的 RTTI 查表。
    //
    // `typeid(*this)` 在虚函数里取的是**动态类型**（不是 `Component`），因此
    // 对每个原生派生类都自动正确——这正是它作为默认实现的前提。这里选择用
    // 虚函数而不是让调用方各自写 `TypeRegistry::Get(typeid(*comp))`，是因为
    // 后者无法被子类改写，而 `ManagedComponent` 必须改写它。
    //
    // 未注册类型返回 nullptr（与 `TypeRegistry::Get` 的契约一致）。调用方
    // 必须处理 nullptr —— `.scene` 里未反射的组件本来就会被跳过。
    return TypeRegistry::Get(std::type_index(typeid(*this)));
}

uint32_t ComponentTypeIdOf(const Component* component) {
    if (!component) return 0;

    // 1) 首选：组件自己报告的类型身份（托管组件在这里拿到脚本自己的 ID）
    if (const TypeInfo* ti = component->getTypeInfo()) {
        return ti->typeId;
    }

    // 2) 退路：未注册类型。惰性分配一个非 0 ID，保持"挂载前也能有身份"的
    //    既有不变量（见 TypeRegistry::typeIdOf 的说明）。
    //
    //    这里用 `typeid(*component)` 是**正确的**：走到这一步说明类型根本
    //    没注册进反射表，那么 `getTypeInfo()` 返回 nullptr 只有两种可能——
    //    原生未反射类型（RTTI 就是正确答案），或托管组件（但它一定已注册，
    //    否则宿主无从枚举它）。因此兜底用 RTTI 不会把多个托管脚本混淆。
    return TypeRegistry::TypeIdOf(std::type_index(typeid(*component)));
}

} // namespace Shit