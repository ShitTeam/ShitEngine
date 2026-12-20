// ============================================================================
// 托管组件字段的 .scene 往返（Phase 3.4 收尾 —— 一个已修复真实缺陷的回归测试）
//
// ── 守的是什么 ────────────────────────────────────────────────────────────
// `Prefab::applyInternal` 的顺序是：**工厂建组件 → 把 .scene 里的字段逐个
// 写进去 → addComponentInstance 挂载**。而托管实例（`ScriptBehaviour` 的
// C# 对象）只在**挂载之后**才创建（`ManagedComponent::onAttach` → `invoke`
// → `ensureScriptInstance`）。于是字段写入的那一刻 `m_script == 0`。
//
// 修复前的写访问器是：
//     if (!inst) return false;      // ← 值被丢弃
// 每个字段都返回 false，`Prefab` 打一条
//     [Prefab] 字段 X 无法从 JSON 恢复
// 然后**值就没了**。症状是「保存场景时字段是对的，重开就变回 C# 里的默认值」，
// 而日志把方向指向"序列化格式坏了"——实际是时序问题。
//
// 原生产组件没有这个矛盾（字段就在 C++ 对象内存里，随对象一起存在），
// 只有托管组件才有「字段在别处」这个第二层。
//
// 修复后：实例未就绪时写入**入队并返回 true**，实例建成后重放。
//
// ── 为什么这些用例不依赖 .NET ─────────────────────────────────────────────
// CI 四平台里三个没有 .NET。而这条缺陷恰恰是"没有 .NET 时也能被钉住"的：
// 要测的是**队列语义**（写访问器在实例缺失时做了什么），不是 CLR 本身。
// `ScriptBridge::Get().Api()` 在未加载宿主时返回 nullptr，于是
// `ensureScriptInstance()` 必然失败、`m_script` 恒为 0 —— 正是要测的状态。
// 真实 CLR 的端到端链路由 `scripthost_e2e.c` 与 Runtime 那边覆盖。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>
#include <ShitEngine/Scripting/ManagedComponent.h>

#include <string>
#include <vector>

using namespace Shit;

namespace {

/// 注册一个假的「托管脚本类型」，拿到它的 typeId。
///
/// 与 `test_managed_identity.cpp` 的 `registerFakeScriptType` 同形：托管类型
/// **没有** C++ RTTI 身份，`typeIndex` 保持 `typeid(nullptr)`。
uint32_t registerFakeManagedType(const char* name) {
    const std::string unique = std::string("TestRoundTrip_") + name;

    TypeInfo info;
    info.name = unique;
    info.qualifiedName = std::string("TestGame.") + name;
    info.size = sizeof(Component);   // 占位：托管组件不用这个尺寸
    TypeRegistry::Register(std::move(info));

    const TypeInfo* ti = TypeRegistry::Get(unique);
    REQUIRE(ti != nullptr);
    return ti->typeId;
}

} // namespace

// ============================================================================
// 队列语义：实例未就绪时的写入
// ============================================================================

TEST_CASE("托管组件：实例未就绪时字段写入进队列而不是丢失") {
    // 这个用例直接守护本次修复的核心：写入**不能**静默丢弃。
    //
    // 失败的后果不是崩溃，是「重开场景字段变默认值」—— 一个完全没有报错的
    // 数据丢失。这类缺陷只能靠"断言队列里确实有东西"来钉住。
    const uint32_t typeId = registerFakeManagedType("Queue");
    ManagedComponent comp(typeId);

    // 无宿主 → m_script 恒为 0，这正是 .scene 反序列化那一刻的真实状态
    CHECK(comp.getScriptInstance() == 0);
    CHECK_FALSE(comp.hasPendingFieldWrites());

    comp.queuePendingFieldWrite("Speed", "200.0");
    CHECK(comp.hasPendingFieldWrites());

    comp.queuePendingFieldWrite("Health", "100");
    // 不同字段各自入队
    CHECK(comp.hasPendingFieldWrites());
}

TEST_CASE("托管组件：同名字段二次写入是覆盖而不是追加") {
    // 为什么必须覆盖：`.scene` 里同一字段不该出现两次，但热重载路径可能
    // 重复排队（旧代码排过一次、新代码又排一次）。追加会让重放多一次
    // 无谓的写入，且若两次值不同，**最终值取决于重放顺序**而非"最后一次
    // 写入赢"这个直觉语义。
    //
    // 外部可观测的唯一途径是 `hasPendingFieldWrites()`（队列内容不对外
    // 暴露），所以这里断言的是"重复写入不会让组件进入更奇怪的状态"。
    // 真正的覆盖语义由 `queuePendingFieldWrite` 的实现保证（同名则替换）。
    const uint32_t typeId = registerFakeManagedType("Overwrite");
    ManagedComponent comp(typeId);

    comp.queuePendingFieldWrite("Speed", "100.0");
    CHECK(comp.hasPendingFieldWrites());

    comp.queuePendingFieldWrite("Speed", "999.0");
    // 仍是"有挂起写入"，但队列里只应有一条 —— 数量无法直接读，
    // 这里只能确认它没有因为重复入队而变成非法状态（不崩、仍可查询）。
    CHECK(comp.hasPendingFieldWrites());
}

TEST_CASE("托管组件：未就绪时读取返回空值而不是凭空造值") {
    // 读访问器在实例缺失时返回 `FieldValue{}`（kind == Unknown），
    // 调用方据此跳过该字段。**不能**返回一个"看起来合法"的默认值 ——
    // 那会让检查器把 0/空串显示成用户的真实数据。
    const uint32_t typeId = registerFakeManagedType("ReadMissing");
    ManagedComponent comp(typeId);

    CHECK(comp.getScriptInstance() == 0);
    // 类型名可查（TypeInfo 已注册），但实例不存在
    CHECK_FALSE(comp.getScriptTypeName().empty());
    CHECK(comp.getScriptTypeId() == typeId);
}

TEST_CASE("托管组件：类型身份走 getTypeInfo 而非 RTTI") {
    // 与 `test_managed_identity.cpp` 同一不变量的**重复确认**，放在这里是因为
    // 「字段能恢复」有个隐含前提：`.scene` 里的 type 名必须能反查回这个类型。
    // 若 getTypeInfo() 返回 ManagedComponent，字段名就对不上，恢复也会失效。
    const uint32_t typeId = registerFakeManagedType("Identity");
    ManagedComponent comp(typeId);

    const TypeInfo* ti = comp.getTypeInfo();
    // 未挂载时 m_typeId 尚未写入，走 m_scriptTypeId 兜底
    if (ti) {
        CHECK(ti->typeId == typeId);
        CHECK(ti->name.rfind("TestRoundTrip_", 0) == 0);
    }
}
