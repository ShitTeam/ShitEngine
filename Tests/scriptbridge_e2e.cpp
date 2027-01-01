// ============================================================================
// ScriptBridge 端到端冒烟（引擎侧 ScriptBridge ↔ 真 ShitScriptHost.dll ↔ CLR）
//
// ── 为什么需要它（“测试绿 ≠ 链路通”的教训）─────────────────────────────────
// `scripthost_e2e.c` 直接调宿主函数表，绕开了 `ScriptBridge`（类型注册、字段
// 访问器安装、factory、热重载屏障都在这里）。Editor 的 5 个 C# 链路缺陷里有
// 三个的修法落在 `ScriptBridge` —— 但此前没有任何自动化用例真正在**进程内加载
// 一份 ShitEngine.dll + ShitScriptHost.dll** 走 `ScriptBridge::Load`。
// 本用例把上一轮真机 E2E 的引擎侧链路做成可重复的冒烟测试：
//
//   1. `ScriptBridge::Load(exeDir/ShitScriptHost.dll, exeDir/SampleScripts.dll)`
//      —— 与 Editor/Runtime 同一个入口、同一份进程内 ShitEngine.dll
//   2. 托管类型注册进 TypeRegistry；每个脚本 TypeInfo 的反射基类链能走到
//      Component（Editor「Add Component」菜单 / ComponentRef 可赋值性靠它）
//   3. 场景文件（.scene）里已写好的 SamplePlayer 组件被反序列化成 ManagedComponent，
//      字段（Speed=123 / Title）经挂载前的入队 + 实例建成后的重放生效
//   4. `SceneManager::Update()` → BehaviorSystem 驱动 OnStart → 改 Title（真 Script_Invoke）
//   5. 实例存活时经 `FieldInfo` 访问器写字段 → 读回
//   6. 「每类型一组件」：同一对象再加一份 SamplePlayer 被丢弃；SampleSpinner 另占槽位
//   7. `ScriptBridge::ReloadWithSceneBarrier("")`：热重载后新实例仍在、**字段值保留**
//      （Speed=456 / Title="热重载前" / Health=77），`isStarted` 复位，再 update 重新 OnStart
//   8. 销毁场景 → `ScriptBridge::Unload()` → `IsAvailable()` 为假
//
// ── 允许 SKIP（返回 77）────────────────────────────────────────────────────
// 找不到 `ShitScriptHost.dll` / `SampleScripts.dll`、或宿主起不来（无 .NET 运行时）
// → 说明这条可选链路在本机未构建，和 `scripthost_e2e.c` 同一约定。
// 目标只在 `if(TARGET ShitScriptHost)` 下创建（宿主仅 Windows 构建）。
//
// 编译为独立可执行（`ShitScriptBridgeE2E`），不塞进 ShitEngineTests：
// 它要真的启动 CoreCLR，而主测试套件必须保持零 .NET 依赖。
// ============================================================================

#include <ShitEngine.h>
#include <ShitEngine/Scripting/ManagedComponent.h>

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace Shit;
using nlohmann::json;

namespace {

constexpr int kSkipCode = 77;

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const char* what) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::printf("  [FAIL] %s\n", what);
        std::fflush(stdout);
    } else {
        std::printf("  [ok]   %s\n", what);
    }
}

const FieldInfo* findField(const TypeInfo* ti, const char* name) {
    if (!ti) return nullptr;
    for (const auto& f : ti->fields) {
        if (f.name == name) return &f;
    }
    return nullptr;
}

/// 经 FieldInfo 访问器读一个数值字段（托管字段的读走 Script_ReadField）。
double readNumber(const FieldInfo& f, void* obj) {
    const json j = FieldCodec::ToJson(f, obj);
    if (!j.is_number()) return std::nan("");
    return j.get<double>();
}

std::string readString(const FieldInfo& f, void* obj) {
    const json j = FieldCodec::ToJson(f, obj);
    if (!j.is_string()) return {};
    return j.get<std::string>();
}

/// 托管 TypeInfo 的反射基类链是否经过 Behavior 并到达 Component
/// （与 Editor/componentmenu.h 的 isComponentDerived 同一判据）。
bool reachesComponentThroughBehavior(const TypeInfo* ti, bool* sawBehavior = nullptr) {
    bool behavior = false;
    bool component = false;
    for (const TypeInfo* b = ti; b; b = b->baseType) {
        if (b->name == "Behavior") behavior = true;
        if (b->name == "Component") component = true;
    }
    if (sawBehavior) *sawBehavior = behavior;
    return component && behavior;
}

ManagedComponent* findManaged(GameObject* go, const std::string& scriptName) {
    ManagedComponent* found = nullptr;
    go->forEachComponent([&](Component* c) {
        if (found) return;
        if (auto* mc = dynamic_cast<ManagedComponent*>(c)) {
            if (mc->getScriptTypeName() == scriptName) found = mc;
        }
    });
    return found;
}

std::string readDescriptor(const ShitScriptHostApi* api, int32_t index) {
    const int32_t need = api->Host_GetTypeDescriptor(index, nullptr, 0);
    if (need <= 0) return {};
    std::vector<char> buf(size_t(need) + 1, '\0');
    if (api->Host_GetTypeDescriptor(index, buf.data(), uint32_t(buf.size())) != need) return {};
    return std::string(buf.data(), size_t(need));
}

/// 临时场景文件：写 → 交给 SceneManager::LoadSceneFromFile → 立即删除。
struct TempSceneFile {
    std::filesystem::path path;
    TempSceneFile(const std::filesystem::path& dir, const json& doc) {
        path = dir / "scriptbridge_e2e_probe.scene";
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << doc.dump(2);
    }
    ~TempSceneFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

} // namespace

int main(int argc, char** argv) {
    std::printf("== ScriptBridge C# 链路端到端冒烟 ==\n");

    // ── 定位 exe 同目录的宿主与示例脚本程序集（与 Editor 的查找顺序一致：exe 目录优先）──
#ifdef _WIN32
    const char* kHostName = "ShitScriptHost.dll";
#else
    const char* kHostName = "ShitScriptHost.so";
#endif
    const char* kAssemblyName = "SampleScripts.dll";

    std::filesystem::path exeDir = std::filesystem::current_path();
    if (argc > 0 && argv[0] && *argv[0]) {
        std::error_code ec;
        const auto p = std::filesystem::absolute(std::filesystem::path(argv[0]), ec);
        if (!ec && p.has_parent_path()) exeDir = p.parent_path();
    }
    const std::filesystem::path hostPath = exeDir / kHostName;
    const std::filesystem::path assemblyPath = exeDir / kAssemblyName;

    if (!std::filesystem::exists(hostPath)) {
        std::printf("  [skip] 未找到 %s（宿主未构建？）\n", hostPath.string().c_str());
        return kSkipCode;
    }
    if (!std::filesystem::exists(assemblyPath)) {
        std::printf("  [skip] 未找到 %s（示例脚本未构建？）\n", assemblyPath.string().c_str());
        return kSkipCode;
    }

    // ── 引擎非图形部分的最小引导（与 ShitEngineTests main 相同；不 SDL_Init）──
    Log::Init();
    TypeRegistry::InitBuiltinTypes();
    RegisterEngineReflectedTypes();

    ScriptBridge& bridge = ScriptBridge::Get();

    // ── ① 加载宿主 + 程序集（引擎侧唯一入口）──
    if (!bridge.Load(hostPath.string(), assemblyPath.string())) {
        const std::string& err = bridge.GetLastHostError();
        // 宿主起不来最常见的原因是本机没有 .NET 运行时 → 与 scripthost_e2e 同样 SKIP
        std::printf("  [skip] 宿主未能启动（无 .NET 运行时？）：%s\n", err.c_str());
        return kSkipCode;
    }
    check(bridge.IsAvailable(), "ScriptBridge::Load 成功，宿主就绪");
    check(bridge.Api() != nullptr, "ScriptBridge 持有宿主函数表");
    if (!bridge.Api()) return 1;

    // ── ② 托管类型注册进 TypeRegistry ──
    const TypeInfo* playerTi = TypeRegistry::Get("SamplePlayer");
    const TypeInfo* spinnerTi = TypeRegistry::Get("SampleSpinner");
    check(playerTi != nullptr, "TypeRegistry 里能按裸名找到 SamplePlayer");
    check(spinnerTi != nullptr, "TypeRegistry 里能按裸名找到 SampleSpinner");
    if (!playerTi || !spinnerTi) {
        std::printf("== 失败（%d/%d）==\n", g_failures, g_checks);
        return 1;
    }
    check(playerTi->qualifiedName == "SampleGame.SamplePlayer", "qualifiedName 是 C# 全名");
    check(playerTi->typeId != 0 && spinnerTi->typeId != 0 && playerTi->typeId != spinnerTi->typeId,
          "两个脚本类型拿到不同的非零稳定 typeId");
    const uint32_t playerTypeId = playerTi->typeId;

    // 反射基类链：Editor「Add Component」菜单（isComponentDerived）与 ComponentRef
    // 可赋值性（isAssignable）都沿 baseType 链找 "Component"。漏挂 = 脚本永远不进菜单，
    // 且没有任何报错（本轮修 ScriptBridge::registerManagedTypes 时补上）。
    bool playerSawBehavior = false;
    bool spinnerSawBehavior = false;
    check(reachesComponentThroughBehavior(playerTi, &playerSawBehavior),
          "SamplePlayer 的反射基类链：SamplePlayer → Behavior → Component");
    check(reachesComponentThroughBehavior(spinnerTi, &spinnerSawBehavior),
          "SampleSpinner 的反射基类链：SampleSpinner → Behavior → Component");
    check(playerSawBehavior && spinnerSawBehavior, "脚本类型的直接反射基类是 Behavior");

    // 描述符 JSON 契约：不再输出已删除的 allowMultiple 开关
    {
        std::string all;
        const int32_t n = bridge.Api()->Host_GetTypeCount ? bridge.Api()->Host_GetTypeCount() : 0;
        for (int32_t i = 0; i < n; ++i) all += readDescriptor(bridge.Api(), i);
        check(n >= 2, "宿主至少注册了 2 个脚本类型");
        check(all.find("\"allowMultiple\"") == std::string::npos,
              "类型描述符 JSON 不再输出 allowMultiple（每类型一组件，无多实例开关）");
    }

    // ── ③ 场景加载：.scene 里写好的 SamplePlayer → ManagedComponent + 字段重放 ──
    json sceneDoc = {
        { "version", SceneSerializer::kVersion },
        { "objects", json::array({
            json{
                { "name", "Hero" },
                { "parent", -1 },
                { "data", json::array({
                    json{ { "type", "TransformComponent" },
                          { "fields", json{ { "m_position", json::array({ 320.0, 240.0 }) } } } },
                    json{ { "type", "SamplePlayer" },
                          { "fields", json{
                              { "Speed", 123.0 },
                              { "Title", "场景里改过的标题" },
                              { "Health", 77 },
                          } } },
                }) },
            },
            json{
                { "name", "Probe" },
                { "parent", -1 },
                { "data", json::array({
                    json{ { "type", "TransformComponent" },
                          { "fields", json{ { "m_position", json::array({ 0.0, 0.0 }) } } } },
                    json{ { "type", "NativeProbe" }, { "fields", json::object() } },
                }) },
            },
        }) },
    };

    bool loaded = false;
    {
        TempSceneFile sceneFile(std::filesystem::temp_directory_path(), sceneDoc);
        loaded = SceneManager::LoadSceneFromFile(sceneFile.path.string());
    }
    check(loaded, "SceneManager::LoadSceneFromFile 加载含 C# 脚本组件的场景成功");

    Scene* scene = SceneManager::GetCurrentScene();
    check(scene != nullptr, "当前场景非空");
    if (!scene) {
        std::printf("== 失败（%d/%d）==\n", g_failures, g_checks);
        return 1;
    }

    GameObject* hero = scene->findGameObjectByName("Hero");
    check(hero != nullptr, "场景里找到 Hero 对象");
    if (!hero) {
        std::printf("== 失败（%d/%d）==\n", g_failures, g_checks);
        return 1;
    }

    ManagedComponent* player = findManaged(hero, "SamplePlayer");
    check(player != nullptr, "Hero 上的 SamplePlayer 反序列化为 ManagedComponent");
    check(hero->getComponent<TransformComponent>() != nullptr, "Hero 同时持有原生 TransformComponent");
    if (!player) {
        std::printf("== 失败（%d/%d）==\n", g_failures, g_checks);
        return 1;
    }

    // 托管实例在挂载时创建（onAttach → ensureScriptInstance），且字段在挂载前入队、建成后重放
    check(player->getScriptInstance() != 0, "挂载后已创建托管脚本实例（GCHandle 非空）");
    check(player->getOwner() == hero, "托管代理的 owner 是 Hero");
    check(player->getTypeInfo() == playerTi, "托管代理报告的类型身份是脚本自己的 TypeInfo");

    const FieldInfo* speedField = findField(playerTi, "Speed");
    const FieldInfo* titleField = findField(playerTi, "Title");
    const FieldInfo* healthField = findField(playerTi, "Health");
    check(speedField && titleField && healthField, "SamplePlayer 的 [Export] 字段进入 TypeInfo");
    if (!speedField || !titleField || !healthField) {
        std::printf("== 失败（%d/%d）==\n", g_failures, g_checks);
        return 1;
    }

    check(std::fabs(readNumber(*speedField, player) - 123.0) < 1e-4,
          "场景里的 Speed=123 重放到托管实例（不是 C# 默认值 200）");
    check(readString(*titleField, player) == "场景里改过的标题",
          "场景里的 Title 重放到托管实例");
    check(std::fabs(readNumber(*healthField, player) - 77.0) < 1e-4,
          "场景里的 Health=77 重放到托管实例");
    check(std::fabs(readNumber(*speedField, player) - 200.0) > 1.0,
          "读到的不是 C# 默认值（确认重放确实发生）");

    // ── ④ SceneManager::Update → BehaviorSystem 驱动 OnStart（Script_Invoke）──
    SceneManager::Update();
    check(readString(*titleField, player) == "已开始",
          "第一次 update 触发 OnStart（SamplePlayer.OnStart 把 Title 设为「已开始」）");
    check(std::fabs(readNumber(*speedField, player) - 123.0) < 1e-4,
          "OnStart 不破坏已重放的 Speed=123");

    // ── 运行时包装 API（NativeProbe 在真实宿主里走 NativeWorldBackend → C ABI）──
    {
        const TypeInfo* probeTi = TypeRegistry::Get("NativeProbe");
        check(probeTi != nullptr, "TypeRegistry 里能找到 NativeProbe");
        GameObject* probeGo = scene->findGameObjectByName("Probe");
        check(probeGo != nullptr, "场景里找到 Probe 对象");
        ManagedComponent* probe = probeGo ? findManaged(probeGo, "NativeProbe") : nullptr;
        check(probe != nullptr, "Probe 上挂载了 NativeProbe 托管组件");
        if (probeTi && probe) {
            const FieldInfo* reportField = findField(probeTi, "Report");
            const FieldInfo* passedField = findField(probeTi, "Passed");
            check(reportField && passedField, "NativeProbe 的 Report/Passed 字段进入 TypeInfo");
            if (reportField && passedField) {
                const std::string report = readString(*reportField, probe);
                const double passed = readNumber(*passedField, probe);
                if (!report.empty() && report != "OK") {
                    std::printf("  [info] NativeProbe failures: %s\n", report.c_str());
                }
                check(report == "OK", "运行时包装 API 全链路检查（字段/属性/组件/层级）通过");
                check(std::fabs(passed - 18.0) < 0.5, "NativeProbe 通过断言数 = 18");
            }
        }
    }

    // ── ⑤ 实例存活时经 FieldInfo 访问器写字段 → 读回 ──
    check(FieldCodec::FromJson(*speedField, player, json(456.0)), "FieldCodec 写 Speed=456 返回 true");
    check(std::fabs(readNumber(*speedField, player) - 456.0) < 1e-4, "读回 Speed=456（写穿到托管实例）");
    check(FieldCodec::FromJson(*titleField, player, json("热重载前")), "写 Title=「热重载前」返回 true");
    check(readString(*titleField, player) == "热重载前", "Title 写回后读回「热重载前」");

    // ── ⑥ 每类型一组件（真实脚本类型）：同类第二份被丢弃；不同类另占槽位 ──
    const size_t countBefore = hero->getComponents().size();
    Component* dupPlayer = static_cast<Component*>(playerTi->Create());   // 走 factory（与 Editor Add Component 同一条路）
    check(dupPlayer != nullptr && dupPlayer != player, "脚本 factory 每次产出一个新的 ManagedComponent 代理");
    if (dupPlayer) {
        Component* attached = hero->addComponentInstance(dupPlayer);
        check(attached == player, "同一对象再加一份 SamplePlayer：丢弃新实例，返回已有实例");
        check(hero->getComponents().size() == countBefore, "组件表里 SamplePlayer 仍只有一份");
    }

    Component* spinnerRaw = static_cast<Component*>(spinnerTi->Create());
    check(spinnerRaw != nullptr, "SampleSpinner factory 可用");
    Component* spinnerAttached = spinnerRaw ? hero->addComponentInstance(spinnerRaw) : nullptr;
    auto* spinner = dynamic_cast<ManagedComponent*>(spinnerAttached);
    check(spinner != nullptr && spinner != player, "不同脚本类 SampleSpinner 另占一个槽位，与 SamplePlayer 共存");
    check(hero->getComponents().size() == countBefore + 1, "Hero 的组件数 +1（Transform + SamplePlayer + SampleSpinner）");
    if (spinner) {
        check(spinner->getScriptTypeName() == "SampleSpinner", "新挂的组件报告脚本类型 SampleSpinner");
        check(spinner->getScriptInstance() != 0, "SampleSpinner 的托管实例已创建");
        const FieldInfo* degField = findField(spinnerTi, "DegreesPerSecond");
        check(degField && std::fabs(readNumber(*degField, spinner) - 90.0) < 1e-4,
              "SampleSpinner 的 [Export] 字段可读（默认 90）");
    }
    Component* dupSpinner = static_cast<Component*>(spinnerTi->Create());
    check(dupSpinner && hero->addComponentInstance(dupSpinner) == spinner, "再加一份 SampleSpinner 也被丢弃并返回已有");
    check(hero->getComponents().size() == countBefore + 1, "重复添加后组件数不变");

    // ── ⑦ 热重载屏障：保留对象 + 字段值，重载后重建实例，OnStart 重新可跑 ──
    // 先让 Title 回到可观察的自定义值（上一轮 update 之外没有再跑 OnStart）
    check(readString(*titleField, player) == "热重载前", "热重载前 Title=「热重载前」");
    const uint64_t oldScriptHandle = player->getScriptInstance();

    const bool reloaded = bridge.ReloadWithSceneBarrier("");
    check(reloaded, "ScriptBridge::ReloadWithSceneBarrier(\"\") 成功（原地热重载）");
    if (reloaded) {
        const TypeInfo* playerTi2 = TypeRegistry::Get("SamplePlayer");
        check(playerTi2 != nullptr && playerTi2->typeId == playerTypeId,
              "热重载后同名脚本类型拿回同一个稳定 typeId");
        check(reachesComponentThroughBehavior(playerTi2), "热重载后反射基类链仍然完好（仍进 Add Component 菜单）");

        check(hero->getComponents().size() == countBefore + 1, "热重载保留对象与全部组件（含两个不同脚本类）");
        const FieldInfo* speedAfter = findField(playerTi2, "Speed");
        const FieldInfo* titleAfter = findField(playerTi2, "Title");
        const FieldInfo* healthAfter = findField(playerTi2, "Health");
        check(speedAfter && titleAfter && healthAfter, "热重载后新 TypeInfo 的字段访问器就绪");
        if (speedAfter && titleAfter && healthAfter) {
            check(player->getScriptInstance() != 0, "热重载后托管实例已重建（GCHandle 非空）");
            check(player->getScriptInstance() != oldScriptHandle, "重建后的实例句柄是新的（旧句柄作废）");
            check(std::fabs(readNumber(*speedAfter, player) - 456.0) < 1e-4,
                  "热重载后 Speed 保持 456（修复前会掉回 C# 默认值 200）");
            check(readString(*titleAfter, player) == "热重载前",
                  "热重载后 Title 保持「热重载前」（修复前会被新实例的默认值覆盖）");
            check(std::fabs(readNumber(*healthAfter, player) - 77.0) < 1e-4,
                  "热重载后 Health 保持 77");
            check(!player->isStarted(), "热重载后 OnStart 状态复位（等待下一次 update 重新执行）");

            // 下一次 update → OnStart 重新跑（新程序集的新实例），字段已先于 OnStart 重放
            SceneManager::Update();
            check(readString(*titleAfter, player) == "已开始", "热重载后的 update 重新执行 OnStart");
            check(std::fabs(readNumber(*speedAfter, player) - 456.0) < 1e-4,
                  "重新 OnStart 后 Speed 仍为 456");
        }
    }

    // ── ⑧ 清理顺序：先销毁场景（ManagedComponent 释放 GCHandle），再 Unload 宿主 ──
    SceneManager::Destroy();
    check(SceneManager::GetCurrentScene() == nullptr, "SceneManager::Destroy 后无当前场景");
    bridge.Unload();
    check(!bridge.IsAvailable(), "ScriptBridge::Unload 后宿主不再可用");
    check(TypeRegistry::Get("SamplePlayer") == nullptr, "Unload 后托管类型已从 TypeRegistry 注销");

    if (g_failures == 0) {
        std::printf("== 通过（%d/%d）==\n", g_checks, g_checks);
        return 0;
    }
    std::printf("== 失败（%d/%d）==\n", g_failures, g_checks);
    return 1;
}
