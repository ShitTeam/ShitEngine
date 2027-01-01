# ShitEngine 架构评审与「走向 Unity 级工作流 + C# 脚本」路线图

> 评审对象：`ShitEngine`（C++20 + SDL3 的 2D 引擎，单人开发，19 个月 / 316 commits）
> 评审视角：**要让它像 Unity 一样成熟，且未来支持 C# 脚本**——那么今天哪些决策会成为天花板。
> 本文档分两部分：**诊断**（§0–§5）与**计划**（§6）。计划已按依赖排序，可逐条执行。

---

## 0. 一句话结论

引擎本身不差——反射 + 代码生成 + 组件模型 + 编辑器内嵌引擎，这套骨架**已经比多数业余引擎完整**。

但**C# 脚本的成败不取决于「能不能 host CLR」**——host CLR 是几千行机械工作。它取决于三个已经写死的既有决策：

| # | 现有决策 | 为什么它会挡住 C# | 改动量 |
|---|---------|------------------|--------|
| 1 | 组件身份 = `std::type_index(typeid(T))` | C# 类没有 C++ `type_info`，无法作为容器 key，也无法参与「每类型一实例」判定 | ✅ 已解决（稳定 `TypeId`） |
| 2 | `FieldInfo = offset + size + memcpy` | C# 字段没有 C++ 内存偏移，序列化/检查器/撤销全部失效 | ✅ 已解决（`FieldKind` + accessor） |
| 3 | 引擎 API 是类级 `SHIT_API` C++ 导出 | 托管侧只能 P/Invoke 纯 C，无稳定 ABI 就无托管绑定 | 中大 |

**这三处不先做，「支持 C#」的结果一定是：另写一套影子对象模型 + 两套序列化 + 两套检查器，然后把引擎维护成两个引擎。**
反过来，这三处做完，C# 是水到渠成的增量；而且**每一项本身就立刻回本**（见 §3），不是纯为 C# 投机。

---

## 1. 实测现状

- **规模**：19 个月 / 316 commits / 单人。引擎 11.2k 行（62 头 + 56 实现），编辑器 12.5k 行（72 文件），扫描器 1.0k 行，Runtime ~100 行。
- **最大文件**：`Editor/mainwindow.cpp` 1,966 行、`Editor/inspector.cpp` 1,270 行（审计已标记职责过载，属实）。
- **测试**：✅ **144 用例 / 1615 断言**（`Tests/`，doctest + ctest，`BUILD_TESTS=ON`），MSVC 与 MinGW 双工具链验证；CI 在 `test` job（Linux headless）与四平台构建 job 各跑一次。
- **CI**：`check-reflection`（BUILD_TOOLS=ON 生成后 `git diff --exit-code`）+ Windows MSVC / Windows MinGW / Linux GCC / macOS Clang 四平台编译打包。设计是干净的。
- **反射**：`SHIT_REFLECT(BlackList)` 注解 + libClang 扫 AST → `.gen.h`（30 个已入库，靠 CI 防漂移）。`ComponentRef<T>` 被识别为引用字段并用 64 位 UUID 序列化——**这是全项目最接近 Unity 的一处设计**（`Engine/include/ShitEngine/GameObject/ComponentRef.h`）。
- **对象模型**：`GameObject` 持有 `unordered_map<uint32_t typeId, unique_ptr<Component>>`（Phase 1.2）；删除走「延迟删除 + 墓碑 + 先搬出再回调」；`Scene::m_generation` 代数驱动编辑器同步。
- **编辑器**：进程内嵌引擎（`EnginePreview` 持独立 `EngineContext`），每帧全量回读反射字段；撤销 = **整场景 JSON 前后快照**（`Editor/undostack.h:43-51`，无上限、无压缩）。
- **脚本**：C++ 插件 DLL（ABI v2，只导出 4 个 C 函数 + 注册反射类型），`Ctrl+B` → cmake → 卸旧 DLL → 拷新 DLL → 全场景 JSON 快照往返（`Editor/preview.cpp:199-272`）。
- **全库无任何 C# / .NET / mono / dotnet / hostfxr 痕迹**（grep 零命中）。
- **本机环境已具备 C# 落地条件**：.NET SDK `10.0.301`、运行时 `10.0.9` + `6.0.21`、`Microsoft.NETCore.App.Host.win-x64`（含 nethost/hostfxr）。**今天就能做托管宿主 spike。**

---

## 2. 成熟度分解：Unity 的「成熟」其实是 9 条独立轴

「和 Unity 一样成熟」不可达（Unity 是 20 年 / 数百工程师 / 千万行级）。可达的目标是：**2D 引擎范围内，「编辑器 + C# 脚本 + 资产管线 + 热重载」的工作流闭环**。把它拆成可度量的 9 条轴，才能排优先级：

| # | 能力轴 | Unity 的做法 | 你的现状 | 与 C# 的耦合 | 优先级 |
|---|--------|-------------|---------|------------|--------|
| 1 | **反射 / 属性系统** | `SerializedObject` + 可注册的属性绘制器 | ✅ `FieldKind` + accessor（1.4）+ 检查器全量迁移（1.5）；控件注册表待做（1.8） | **阻塞** | **P0** |
| 2 | **类型身份** | `Type.GetType` + 稳定 GUID/全名 | ✅ 稳定 `TypeId`（Phase 1.1–1.3 已完成） | **阻塞** | **P0** |
| 3 | **稳定 API/ABI** | 托管层直连引擎（IL2CPP 时生成 C++） | 类级 C++ 导出，跨 DLL 传 STL 已崩过一次 | **阻塞** | **P0** |
| 4 | 序列化 + 版本迁移 | `.meta` + 版本化 + `ISerializationCallbackReceiver` | v2 JSON，`version` 已校验（Phase 0.4） | 高（C# 字段要走它） | P1 |
| 5 | 资产数据库 | GUID + `.meta` + 依赖图 + 移动重命名自动改写 | **路径字符串即引用** | 中（C# 字段引用资产） | P1 |
| 6 | 脚本运行时 + 热重载 | Mono → IL2CPP / ALC | C++ DLL 全量重建 + 全场景重建 | — | P2 |
| 7 | 编辑器增量同步 / 撤销 | 脏标记 + 动作式 `Undo.RecordObject` | 每帧全量回读 + 整场景快照对 | 中（脚本组件多了会明显卡） | P2 |
| 8 | 渲染 | SRP + Shader | SDL_Renderer 固定管线 | **无** | P3 |
| 9 | 测试与可观测性 | 完整测试套件 + Profiler | ✅ 144 用例 / 1615 断言；仍无剖析设施 | 中（互操作必须有测试） | **P0** |

> **关键排序结论：第 1/2/3/9 条必须在 C# 之前完成，第 4/5 条紧随其后；第 8 条（渲染后端）与 C# 完全无关，先抽接口不换后端即可，别让它挤占 C# 的窗口期。**

---

## 3. 为 C# 铺路：三处必须先改的架构 + 为什么它们本身也回本

### 3.1 类型身份：`type_index` → 稳定 `TypeId`

> **✅ 已落地（Phase 1.1–1.3）**。实现时发现三处原计划未覆盖的细节，见 §6 Phase 1 的「进度」小节。

**现状证据**
- `GameObject.h`：`unordered_map<std::type_index, unique_ptr<Component>>`
- `Scene.h`：系统表同样是 `std::type_index`
- `TypeRegistry` 用 `std::deque<TypeInfo>` 存储，`unregisterType` 要重建全部索引

**为什么要改**
- `std::type_index` 是**进程内 RTTI 地址**。跨 DLL（插件热重载）、跨编译器（MSVC/MinGW）都不稳定。
- **C# 侧根本没有对应物**。`Player.cs` 编译出的类没有 C++ `type_info`，无法成为容器 key。
- 连带问题：`TypeRegistry` 用裸类型名注册，跨命名空间同名类型互相覆盖（`AUDIT.md` S5）。

**改法（已实施）**
```cpp
struct TypeInfo {
    uint32_t     typeId = 0;      // 单调分配、永不复用
    std::string  qualifiedName;   // "Shit::TransformComponent"
    // ...
};
```
- 组件容器键 → `typeId`；`Component::getTypeId()`；
- `TypeRegistry` 存储 → `vector<unique_ptr<TypeInfo>>`（地址永久稳定）；
- 注册键 → `qualifiedName`，裸名索引保留为 `.scene` 兼容兜底。

### 3.2 字段抽象：`offset + memcpy` → `FieldKind + accessor`

> **✅ 已落地（Phase 1.4）**，但**实现形态与本节原设计有三处不同**，都以「更省事且更安全」为准：
>
> 1. **访问器签名用 `FieldValue`，不用 `nlohmann::json`**。原设计让 `read`/`write` 直接收发 JSON，那会把 `nlohmann` 塞进 `TypeInfo.h`（连 `GameObject.h` 都被它传染），而且托管宿主为了产出 JSON 得自己拼字符串。改成中立载体 `FieldValue`（`bool`/`i64`/`double`/`string`/`Vector2`/`Color`/`Rect`）后，`FieldCodec` 负责 `FieldValue ↔ JSON`，`TypeInfo.h` 保持零 JSON 依赖。
> 2. **访问器由 `TypeInfoBuilder` 从成员指针自动安装，扫描器一行未改**。原设计让 Scanner 把 `read`/`write` 写进 `.gen.h`——那会让 30 个已提交的生成文件全部重写、插件侧全部重扫。生成代码里本来就有成员指针，信息完整，在 builder 里用 `FieldKindOf<M>()` 编译期推导反而更安全。**实测强制重扫后 30 个 `.gen.h` 逐字节相同。**
> 3. **`kind` 拆得比原设计细**。原设计把数值统一成 `Scalar`，实际拆成 `Int32`/`Int64`/`UInt32`/`UInt64`/`Float`/`Double`——因为 `kind` 同时是检查器控件选择器（1.8）和 JSON 输出宽度的依据，`int` 与 `long long` 的 SpinBox 范围不同、写回宽度也不同。
>
> 另外 `Container` / `Struct` / `AssetRef` 三种 kind 在 1.6 / 1.7 已补齐，见下方各自的落地记录。

**现状证据**（以下为 Phase 1.4 之前的状况，留档对照）
- `TypeInfo.h:47-64`：`GetFieldPtr / GetValue / SetValue` 全是 `base + offset` + `memcpy`
- 字段类型分派是**两份重复的手写白名单**：
  - `Engine/src/ShitEngine/GameObject/Prefab.cpp:45-134`（`fieldToJson` / `fieldFromJson`，逐分支 `size` 守卫，写得很谨慎）
  - `Engine/src/ShitEngine/Scene/SceneSerializer.cpp:32-81`（`serializeFieldValue` / `deserializeFieldValue`，同样的白名单，但用 `try/catch` 兜底——**两者语义已经不一致了**）
- 检查器第三条白名单：`Editor/inspector.cpp`（`float` / `int`+size / `bool` / `Vector2` / `std::string` / 枚举 / 兜底只读 QLabel；且组件页与系统页各有一份逐行重复的实现）
- 因为不支持容器，所有变长数据都退化成「反射 string 载体」：`Tilemap::m_gridData`、`Animator::m_animatorData`、`AnimationComponent::m_clipsData`

**为什么要改**
- C# 字段没有 C++ offset。唯一干净解是让 `FieldInfo` 自带读写通道，native 字段用成员指针实现（零开销），managed 字段用托管回调实现。
- 而且这正好**一次性消灭三份重复白名单**——这是 `AUDIT.md` §5.0.B 第 2 条建议的「单一 FieldCodec」，只是本评审认为应该做成**字段自带访问器**而不是一个外部 codec 函数（这样 managed 字段才能接入）。

**最终实现（Phase 1.4 实际落地的形态）**

```cpp
// Engine/include/ShitEngine/Reflection/FieldKind.h
enum class FieldKind : std::uint8_t {
    Unknown = 0,   // 不可编解码（指针 / 不透明结构体 / 托管侧未声明）——一律跳过
    Bool, Int32, Int64, UInt32, UInt64,
    Float, Double,
    String, Vector2, Color, Rect,
    Enum,          // 底层按 4 字节整数；常量表在 TypeInfo::enumValues
    ComponentRef,  // ComponentRef<T>，值 = 目标组件 UUID
    AssetRef,      // 资产引用（1.7）：值形状与 String 相同，今天存路径
    Container,     // vector<T>（1.6）：值 = FieldValue::elements
    Struct,        // 反射聚合体（1.6）：值 = FieldValue::members
};

// 与内存布局无关的中立载体：托管字段的值不在 C++ 对象内存里
struct FieldValue {
    FieldKind kind = FieldKind::Unknown;
    bool b; std::int64_t i; double d;
    Vector2 vec2; Color color; Rect rect; std::string str;
};

struct FieldInfo {
    // ...现有 name/offset/size/typeName/meta/refType
    FieldKind   kind = FieldKind::Unknown;
    FieldReadFn  read;    // std::function<FieldValue(const void*)>
    FieldWriteFn write;   // std::function<bool(void*, const FieldValue&)>

    FieldKind effectiveKind() const;             // kind 未设置时按 typeName+size 回退
    FieldValue ReadValue(const void* obj) const; // 统一入口（下游一律走这里）
    bool WriteValue(void* obj, const FieldValue&) const;
};
```

- **native 访问器**由 `TypeInfoBuilder::installMemberAccessors` 从成员指针安装（`FieldKindOf<M>()` 编译期推导 + `self->*member` 解引用）；
- **托管宿主**注册 C# 字段时注入自己的 `read`/`write`（内部转 `GCHandle` → 托管 getter）；
- `FieldCodec` 负责 `FieldValue ↔ JSON`，并提供字段级 / 属性级便捷入口；
- `Prefab` / `SceneSerializer` / `Inspector` 已改走 `FieldCodec` / accessor（属性白名单已删、两份检查器字段编辑器已合并）；`UndoStack` 无需改动（它的快照本就来自 `SceneSerializer`）。

**立刻回本**
1. 三份白名单 → 一份（字段 + 属性各一份入口，共用 `FieldValue` 通道），`AUDIT.md` 的 S3（堆破坏）/S7（`SDL_FRect` 静默不落盘）/S8（异常穿透）三个同根缺陷一起消失。
2. **`Container` 已落地（1.6）**，三处「字符串载体」全部退役：`Tilemap/Animator/AnimationComponent` 不再手写解析/反向同步/长度校验（`AUDIT.md` §2.1 认定的「最高杠杆重构」已兑现）。
3. 检查器已退化成「`FieldKind` → 控件」的单条 `switch`（1.5），并进一步变成**可注册表**（1.8）：加新类型连 `switch` 都不用改（Unity `PropertyDrawer` 的等价物）。1.7 的 `AssetRef` 与 1.6 的 `Container` 控件都只是各注册一行工厂。
4. **C# 字段自动获得检查器编辑 / 撤销 / 序列化，一行检查器代码都不用写。**

---

### 3.3 稳定 C ABI：类级 `SHIT_API` → 版本化 C 函数表

**现状证据**
- 引擎全部公开 API 是 C++ 类 + `SHIT_API`（dllexport/dllimport）
- 跨 DLL 传 `std::string` / `std::vector` 已经出过一次事故（插件 ABI 那次）
- 托管侧 P/Invoke 只能绑定**纯 C 函数 + POD 结构体**

**为什么要改**
- C# 的 `DllImport` 无法绑定 C++ 类方法、STL 类型、异常、模板。
- 即使今天用 `CppSharp` / `SWIG` 生成绑定，生成物与编译器 ABI 强耦合，MSVC/MinGW 之间不通用。

**改法（推荐）**

```c
// Engine/include/ShitEngine/CApi/ShitApi.h
typedef struct ShitApiTable {
    uint32_t size;        // sizeof(ShitApiTable)，版本协商
    uint32_t version;
    void  (*Log)(int level, const char* msg);
    double(*GetDeltaTime)(void);
    void* (*SceneFindObject)(void* scene, const char* name);
    void  (*ComponentGetFloat)(void* comp, const char* field, float* out);
    // ... 只追加，不改布局
} ShitApiTable;
```

- **只追加、不改布局**是唯一能在不破坏旧绑定的前提下演进的 ABI 策略；
- 第一批覆盖 `Log / Time / Input / Scene / GameObject / Component / Transform`（这是 80% 的游戏逻辑用得到的）；
- 一个 `-std=c11` 编译的冒烟测试证明头文件真的是 C（而不是「C++ 编译器能过」）。

**立刻回本**
1. 插件 ABI 稳定化——现在插件必须与引擎同编译器同版本，C ABI 后可以放宽。
2. 为 Lua / Python / Rust 等任何语言的绑定铺路，C# 只是第一个消费者。
3. 强制梳理「引擎对外到底暴露了什么」——现在这个边界是模糊的。

---

## 4. 推荐的 C# 集成架构（在 §3 之上）

```
┌─────────────────────────────────────────────────────────────────┐
│  ShitRuntime.exe / Editor.exe（宿主进程，C++）                   │
│  ┌───────────────────────────────────────────────────────────┐  │
│  │  ShitEngine.dll（现有引擎，零改动或极小改动）              │  │
│  │   ├─ TypeRegistry（稳定 typeId + FieldKind + accessor）    │  │
│  │   ├─ Scene / GameObject / Component（现有对象模型）        │  │
│  │   └─ ShitApiTable（§3.3 的 C 函数表）                     │  │
│  └───────────────────────────────────────────────────────────┘  │
│  ┌───────────────────────────────────────────────────────────┐  │
│  │  ShitScriptHost.dll（新增，托管宿主）                      │  │
│  │   ├─ hostfxr / hostpolicy（CoreCLR 初始化）                │  │
│  │   ├─ AssemblyLoadContext（可卸载，热重载用）               │  │
│  │   ├─ ManagedComponent（Behavior 子类 + GCHandle）          │  │
│  │   └─ ScriptTypeRegistry 托管类型 → TypeInfo（含 accessor） │  │
│  └───────────────────────────────────────────────────────────┘  │
│  ┌───────────────────────────────────────────────────────────┐  │
│  │  ShitEngine.Scripting.dll（C#，随项目编译）                │  │
│  │   ├─ ScriptBehaviour 基类                                  │  │
│  │   ├─ [Export] 特性 → 注册到 FieldInfo(accessor)            │  │
│  │   └─ GetComponent<T>() / Instantiate / Destroy 托管包装    │  │
│  └───────────────────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────────────┘
```

**三个关键设计选择及理由**

1. **脚本组件 = 原生 `ManagedComponent` 代理，而不是「C# 对象直接当组件」**
   `GameObject` 拥有 `unique_ptr<Component>`、组件有虚析构、虚函数驱动（`BehaviorSystem` 只认 `Behavior*`，`BehaviorSystem.cpp:75-95`）。代理是 ShitEngine.dll 内的真 C++ 对象，所有权/生命周期/虚派发全部零改动；C# 对象由代理内的 `GCHandle` 持有。这不是妥协，Unity 的 IL2CPP 也是同一思路。

2. **托管宿主做成独立 DLL，并复用 `PluginManager` ABI v2**
   `PluginManager` 只要求 4 个导出 C 函数 + `RegisterPluginTypes`（`PluginManager.cpp:104-121`）。`ShitScriptHost.dll` 实现同样 4 个函数，内部 host CLR 并注册托管类型——**加载/卸载/来源标记/失败隔离全部零改动**。这是现有架构里最漂亮的一处可复用点。

3. **字段真值在托管侧，`.scene` 只是投影**
   C# 字段是权威值，`FieldInfo::read/write` 负责投影到 JSON。这样：C++ 侧的序列化/撤销/检查器不需要知道托管存在；ALC 卸载重建时，从 `.scene` 快照 + 字段投影恢复即可。

**必须同步定下的三条纪律**（否则会踩 Unity 早期也踩过的坑）
- **一切托管回调只在主线程**（引擎全同步单线程，`AUDIT.md` §2.10）。宿主入口做线程断言，非主线程调用直接报错。
- **托管类型注册必须打 `source` 标记**，与插件同一条 `SetRegistrationSource` 通道，保证 ALC 卸载前能批量清 `TypeInfo`（`TypeRegistry::unregisterTypesBySource`，`TypeRegistry.cpp:107-119`）。
- **卸载屏障**：ALC 卸载前必须先「销毁场景内所有 ManagedComponent + 注销来源系统」，等价于现有 C++ 热重载的 `unregisterSystemsBySource + flushPendingSystemRemovals`（`Scene.h:154-158`）。顺序错了就是 UAF。

---

## 5. 五个需要你拍板的决策（含推荐）

| # | 决策 | 选项 | 推荐 |
|---|------|------|------|
| **D1** | **托管运行时形态** | ①CoreCLR + hostfxr（JIT，可热重载）②NativeAOT（无 JIT，不可热重载，导出体积小）③Mono（已停更，排除） | **编辑器与桌面运行时用 ①CoreCLR**，目标框架 **`net10.0`（LTS，你本机已是 10.0.301 SDK / 10.0.9 运行时）**；导出时提供 ②NativeAOT 作为可选「免运行时」发布路径。**不要一开始就做双轨**，先只有 CoreCLR。 |
| **D2** | **C# 首发平台** | ①四平台一起（Win/Linux/macOS 编译 + 导出）②只 Windows（编辑器 + Runtime），其他平台继续 C++ 插件 | **②只 Windows 首发**。单人开发，跨平台托管宿主的 CI/打包成本很高（`actions/setup-dotnet` ×3 + 各平台自包含运行时 ≈ +60MB/包）。接口层（C ABI + hostfxr）本来就是跨平台的，后补不返工。 |
| **D3** | **组件类型身份** | ①保持 `type_index` + codegen C++ 代理 ②改稳定 `TypeId`（§3.1） | **②**。①会把 C++ 工具链塞进脚本创作循环，等于放弃热重载。 |
| **D4** | **资产引用** | ①路径字符串（1.7 现状：`AssetRef` 已建但内部存路径）②GUID + `.meta` | **②是你的终局，但不必先于 C#**。`FieldKind::AssetRef` 与 `FieldMeta::assetType` 已建好（1.7），GUID 化时只换 `ReadRawValue`/`WriteRawValue` 的实现、不碰 C# 字段写法。**顺序：FieldKind → C# → 资产数据库。** |
| **D5** | **测试门槛** | ①继续人工验证 ②引入 doctest + ctest + CI test job | **②，且必须在 §3.1/§3.2 重构之前落地**。你要动的是对象身份和序列化内核，没有测试网等于闭眼改承重墙。这是本评审唯一「无脑照做」的决策。 |

### D6 · 每类型一组件（2026-12-26 已拍板：**保持硬约束**）

**决策**：同一个 `GameObject` 上，**每种组件类型至多存在一个实例**。原生组件与 C# 脚本一视同仁——**一个脚本类也是一种组件类型**，同一对象不能挂两份同类脚本；要两份同类行为请建两个对象，或拆成两个脚本类。容器键保持 `uint32_t typeId`，不引入「typeId + 实例序号」。

**为什么不改成 Unity 式多实例**：2D 游戏当前的需求（复合碰撞体可拆成子对象或不同碰撞体类型、同一脚本类多份参数通常对应两个实体）用不上；而多实例要同时改容器键、`getComponent` 家族、C ABI 句柄语义、检查器「Add Component」菜单（置灰规则）、`.scene`/`.prefab` 条目与 `Prefab::apply` 的合并逻辑，收益小、回归面大。**如果将来真的需要，另开设计**（反转成本已经写进 `GameObject.h` 的类注释），不要顺手加开关。

**落地的"显式化"**（此前该约束只藏在容器形状里，没有任何文档声明，测试也只有零散三条）：

- **文档**：`Engine/include/ShitEngine/GameObject/GameObject.h` 类注释新增「硬约束：每类型一组件」整段，并写明 `addComponent<T>` / `addComponentInstance` / `getComponent` / `.scene` / C# `AddComponent<T>` / 编辑器菜单六个入口的一致语义；C# SDK 的 `ScriptComponentAttribute`、`GameObject.AddComponent<T>`、`Scene.AddComponent` XML 文档同步；`AGENTS.md`/`CLAUDE.md` 的「GameObject / Component 模式」段落加入该约束；`README.md` 特性列表提一句。
- **删掉误导性的多实例开关**：C# `ScriptComponentAttribute.AllowMultiple` 从**未被引擎实现**（`ScriptBridge` 从不读描述符里的 `allowMultiple`，`ShitScriptHostApi.h` 也注明"C++ 侧恒 false"），写 `AllowMultiple = true` 只会静默无效、让用户以为挂了多份。现已从 `ScriptComponentAttribute`、`ScriptTypeDescriptor`、`ExportScanner`、宿主描述符 JSON 与 `ShitScriptHostApi.h` 的契约注释中一并删除；引擎本就忽略未知 JSON 键，新旧宿主混用不会失败。`ExportScannerTests.ScriptComponentAttribute_HasNoMultiInstanceSwitch` 钉住"不提供开关"。
- **Editor「Add Component」菜单真正列出 C# 脚本类型**：`ScriptBridge::registerManagedTypes` 此前没有为托管 `TypeInfo` 挂反射基类链，而菜单的 `isComponentDerived` 与 `ComponentRef` 可赋值性检查（`isAssignable`）都沿 `baseType` 链查找 `"Component"`——脚本类型因此**永远不出现在菜单里**（`preview.cpp` 注释里"菜单多几个 C# 类型（点上去也真能用）"此前并未兑现）。现注册时 `builder.Base("Behavior")`（`Behavior` 的 `baseType` 是 `Component`；`ManagedComponent` 自身没有反射 `TypeInfo`）。**只加这一行还不够**：`ScriptBridge` 走的是 `TypeRegistry::Register(builder.Finish())` 而不是 `builder.Register<T>()`，而 `TypeRegistry::registerType` 此前不解析 `baseTypeName`（只有 `builder.Register<T>()` 第 388 行或 `ResolveBases()` 才解析）→ `baseType` 仍为 `nullptr`。现 `registerType` 在注册时统一就地解析一次 `baseTypeName`（解析不到留待 `ResolveBases()`），对所有直接 `Register(TypeInfo&&)` 的调用方都生效。脚本类型由此与原生组件走同一套菜单/置灰逻辑：已持有的类型置灰并标「（已有）」。
- **测试**：新增 `Tests/test_component_uniqueness.cpp`（8 个用例）逐个入口钉住——`addComponent<T>` 第二次不构造不重跑生命周期；`addComponentInstance` 丢弃并销毁重复实例（不进 `onCreate`/`onAttach`、不泄漏、不覆盖已有字段与 UUID）；反射工厂路径同样落到已有实例；**托管脚本**不同类可共存、同一类第二份被丢弃、移除后可重挂；`.scene` 同类型重复条目合并为一个实例（后条目字段覆盖前者，再保存自愈为单条）；`Prefab::apply` 对已有组件与重复条目都归并到同一实例；"至多一个"不是"一生一个"（移除后可重加）。C ABI 幂等由既有 `tests/capi_smoke.c` 钉住，C# `AddComponent<T>` 由 `ScriptDispatcherTests` 钉住。
- **自动化冒烟（把真机 E2E 的引擎侧链路变成可重复测试）**：新增 `Tests/scriptbridge_e2e.cpp`（可执行 `ShitScriptBridgeE2E`，`if(TARGET ShitScriptHost)` 下构建，无宿主/无 .NET 时返回 77 SKIP，与 `scripthost_smoke/e2e` 同一约定）。它在**同一个进程、同一份 `ShitEngine.dll`** 里走 `ScriptBridge::Load(exeDir/ShitScriptHost.dll, exeDir/SampleScripts.dll)`（与 Editor/Runtime 同一入口），58 条检查覆盖：宿主就绪 → 托管类型注册/稳定 typeId → **反射基类链到 Component**（本轮修复的回归）→ 描述符 JSON 无 `allowMultiple` → `.scene` 里的 `SamplePlayer` 反序列化成 `ManagedComponent` 且 `Speed=123`/`Title`/`Health=77` 经挂载前入队 + 建成后重放生效 → `SceneManager::Update()` 驱动 `OnStart`（Title→「已开始」）→ `FieldInfo` 写 `Speed=456` 读回 → **同一对象再加一份 `SamplePlayer` 被丢弃返回已有、`SampleSpinner` 另占槽位共存、重复 Spinner 也被丢弃** → `ReloadWithSceneBarrier("")` 成功、同 typeId、**字段 456/「热重载前」/77 全部保留**、`isStarted` 复位、再次 update 重新 `OnStart` → 先 `SceneManager::Destroy()` 后 `Unload()`、类型注销。此前只有真机 Editor 手点才走到 `ScriptBridge` 这一层；CI 的 Windows job 只要构建了宿主（它已装 .NET 10），ctest 就会自动跑它。

**若未来要反转**（单开设计、不要局部打补丁）：容器键需容纳多个实例（`typeId` + 实例序号或 vector），`getComponent<T>()` 约定"返回第一个"并新增 `getComponents<T>()`/`getComponentAt`，C ABI `GameObject_GetComponent`/`AddComponent`/`RemoveComponent` 必须定义多实例下的语义并只追加新函数，编辑器菜单不再置灰而是允许重复添加、检查器要能区分同名组件，`.scene`/`.prefab` 格式与 `Prefab::apply` 的"同类型合并"逻辑全部要改；`ScriptComponentAttribute.AllowMultiple` 只有在那一整套落地后才配重新出现。

---

## 6. 分阶段计划

### Phase 0 · 工程门禁（1–2 周）— 与 C# 无关，但先做

> **进度（已完成 0.1–0.5）**：0.1 / 0.2 / 0.3 / 0.4 / 0.5 已完成并在本地验证（MinGW + MSVC 双工具链，Editor 编译通过）。0.6 仍待处理。

| # | 动作 | 验收 | 状态 |
|---|------|------|------|
| 0.1 | 引入 **doctest**（header-only，零依赖负担）+ `ctest`，CI 加 `test` job | `ctest` 在四平台绿 | ✅ 完成：`Tests/` + `BUILD_TESTS`（默认 ON）+ `testPresets`；CI 新增独立 `test` job，四平台构建 job 各跑一次 `ctest` |
| 0.2 | 首批用例：反射 `offset/size` 与 `offsetof/sizeof` 一致；`.scene`/`.prefab`/`.anim` 往返；固定步循环语义（60Hz / 单帧最多 3 步 / 暂停）；`ResourceManager` 懒加载/失败重试 | ≥20 个用例 | ✅ 完成：**144 用例 / 1615 断言**，覆盖反射一致性、字段语义契约、检查器契约、容器与旧格式迁移、序列化往返、固定步时序、对象模型语义、资源路径（`.anim` 往返待补） |
| 0.3 | 合并两份字段序列化白名单为一个内部 `FieldCodec`（**过渡态**，Phase 1 会被 accessor 取代） | 行为等价，S3/S7/S8 消除 | ✅ 完成：`Shit::FieldCodec`（`ToJson`/`FromJson`/`ShouldSerialize`），统一 size 守卫 + 不抛异常 + 严格对称 |
| 0.4 | `.scene` 读取并校验 `version`；高于引擎版本时**明确报错拒绝**而非静默误解析 | `SceneSerializer.cpp` 前置校验 | ✅ 完成：`checkVersion()` 前置于 `fromJson` / `LoadSceneFromFile` / 编辑器 `openScenePath` 三处 |
| 0.5 | **修文档漂移**：`AGENTS.md` / `CLAUDE.md` 里写的 `SHIT_CLASS` / `SHIT_FIELD` **宏根本不存在**（实测代码里 0 处；真实机制是 `SHIT_REFLECT(BlackList)` 自动反射全部字段 + `SHIT_META(Disable)` 排除） | 已修 | ✅ 已完成（`AGENTS.md` 5 处 + `CLAUDE.md` 5 处 + `ROADMAP.md` 2 处） |
| 0.6 | 修 `AUDIT.md` §4 剩余的 Critical / High | 审计表清空 | ⏳ 待做 |

**Phase 0 的额外产出（原计划外，但都是动反射内核前必须有的地基）**

- **`FixedStepAccumulator`**（`Scene/FixedStepAccumulator.h`）：把埋在 `Scene::update()` 里的固定步时序逻辑提取为可单测的纯数值状态机。原实现只能靠跑游戏肉眼观察，是最容易被后续重构悄悄改坏的地方；提取后由 12 个用例精确锁定。
- **`.scene` 组件顺序确定化**：`Prefab::Capture` 原按 `unordered_map` 迭代顺序输出，save→load→save 会翻转（版本控制噪音 + 脏检查误判 + 撤销栈放大）。改按类型名排序。存量文件下次保存会有一次性顺序变化（加载按名查找，无功能影响）。
- **`Shit::RegisterEngineReflectedTypes()` 公开入口**：`Engine/generated` 是 PRIVATE include，外部 TU 无法直接调生成代码。该入口让「只初始化反射表、不拉起 SDL/窗口」成为可能——**Phase 3 的托管宿主初始化也要靠它**。
- **`SHIT_API` 类的 `static constexpr` 类外定义**：Windows 下 `dllimport` 类常量一旦被绑定引用即需真实符号，否则链接期 `undefined reference to __imp__...`。

> 0.5 值得单独强调：文档说「新增组件字段要能被序列化，**必须加 `SHIT_FIELD`**」，而实际是 BlackList 模式全自动。这条错误会让任何新加入者（或 AI 代理）在对的地方做错的事——**这是当前仓库里 ROI 最高的一处修改，10 分钟。已在本次评审中修掉。**

### Phase 1 · 反射内核升级（3–5 周）— C# 基石 ①②

| # | 动作 | 依赖 | 状态 |
|---|------|------|------|
| 1.1 | `TypeInfo` 加 `typeId` + `qualifiedName`；注册时单调分配 | 0.1 | ✅ |
| 1.2 | `GameObject` 组件容器 key → `typeId`；`Component::getTypeId()`；`Scene` 系统表同步 | 1.1 | ✅ |
| 1.3 | `TypeRegistry` 存储改 `vector<unique_ptr<TypeInfo>>`（彻底消除地址不稳定） | 1.1 | ✅ |
| 1.4 | `FieldInfo` 加 `kind` + `read`/`write` accessor；Scanner 生成 native 实现 | 0.3 | ✅ 见下（实现方式与原计划不同） |
| 1.5 | `Prefab` / `SceneSerializer` / `Inspector` / `UndoStack` 全部改走 accessor | 1.4 | ✅ 见下 |
| 1.6 | `FieldKind::Container`（`vector<T>`）→ 退役 `m_gridData` / `m_animatorData` / `m_clipsData` 三处字符串载体 | 1.4 | ✅ 见下 |
| 1.7 | `FieldKind::AssetRef`（内部仍存路径，为 GUID 化留口） | 1.4 | ✅ 见下 |
| 1.8 | 检查器字段控件改**可注册表**（`FieldKind`/类型名 → 控件工厂），替代 if-else 链 | 1.4 | ✅ 见下 |

**验收（已全部满足）**：`ctest` 全绿（144/1615）；三处字符串载体已删除；检查器无 `typeName == "..."` 硬编码（控件按 `FieldKind` 查注册表）；`.scene` 往返用例覆盖容器、引用与旧格式迁移。

**进度：Phase 1 全部完成（1.1 – 1.8）**。落地时与原计划的差异与额外收益：

- **`typeId` 的分配不是"注册时才有"**：组件可能在反射表初始化之前就挂载（插件早期挂载、编辑器早期初始化、测试夹具）。若那时 `typeId` 返回 0，`GameObject` 的组件键会全塌进同一个桶。实现改为**惰性预分配 + 记账**（`m_orphanTypeIds` / `m_stableIdsByName`），注册时沿用预分配 ID。三条不变量：未注册也有非零 ID、同一类型始终同 ID、注册前后 ID 一致。
- **热重载身份保持**（原计划未提，但 C# 的 Phase 3.5 强依赖）：`qualifiedName → typeId` 是一份**永不清理**的账本，插件 DLL 卸载再加载后 `typeid` 地址全变，但同名类型能拿回原 ID——已加载场景里的组件不会因为一次热重载就失去类型身份。重复注册则就地更新 `TypeInfo`（地址不变）并保留原 ID。
- **`AUDIT.md` S5 顺带修掉**：注册键从裸名改为 `qualifiedName`，裸名索引保留为 `.scene` 兼容兜底；冲突时保留首个并 WARN，不再静默覆盖。ReflectionScanner 同步改为输出限定名，且**不再剥离基类命名空间前缀**（跨命名空间继承现在能精确解析）。
- **`unregisterType` 从 40 行补丁缩到 15 行**：`deque` → `vector<unique_ptr>` 后元素地址永久稳定，"重建全部索引 + 重连所有 baseType" 这两段防御性代码彻底不需要了。
- **`removeComponent(std::type_index)` 保留为兼容包装**，新增 `removeComponentById(uint32_t)` 作为主入口（编辑器检查器已迁移）。旧签名不删是为了不打断插件侧现有代码，Phase 2 的 C ABI 落地后再评估移除。
- **测试**：`Tests/test_type_identity.cpp`，17 个用例 / 190 条断言，其中两条专门锁 Phase 1.3 的收益——"卸载其他类型后 `TypeInfo` 地址不变"与"卸载后重注册拿回原 ID"。

**1.4 的实现方式与原计划不同，值得记录**

原计划写的是「Scanner 生成 native 实现」——即让扫描器把访问器代码写进 `.gen.h`。实际实现改成了**由 `TypeInfoBuilder` 从成员指针自动安装**（`installMemberAccessors`），扫描器一行未改。三个理由：

1. **`.gen.h` 的形态不用变**。生成代码里本来就有成员指针（`&Shit::TransformComponent::m_rotation`），信息完整。把访问器塞进生成文件会让 30 个已提交的 `.gen.h` 全部重写，插件侧还得重扫一遍——而重扫是跨平台 diff 的高风险区（CI 的 `check-reflection` 就在盯这个）。实测强制重扫后 30 个文件**逐字节相同**。
2. **类型安全在编译期**。`FieldKindOf<M>()` 是模板推导，任何类型拼写错误在编译期就暴露；若由扫描器写字符串再由运行时解释，错的是运行时。
3. **托管字段走的是另一条路**（脚本宿主自己填 `read`/`write`），两条路在 `FieldInfo` 上汇合。扫描器不参与托管字段，因此它本来就不该是访问器的唯一来源。

另外三处原计划未预料到的问题：

- **`FieldInfo` 是公开结构体，必须保留手工构造路径**。插件/测试/编辑器都可能只填 `typeName` / `offset` / `size` 就构造 `FieldInfo`，那类字段的 `kind` 是默认 `Unknown`。若下游只看 `kind`，这些字段会突然全部变成"不可序列化"——重构不能引入这种倒退。因此加了 `effectiveKind()`：`kind` 未设置时按旧逻辑回退推导。
- **属性也需要 `kind`**。原计划只提字段，但 `Prefab.cpp` 里为属性单独维护了第二份类型白名单（`propertyToJson` / `propertyFromJson`）。给 `PropertyInfo` 补 `kind` 后这份白名单直接删除，属性与字段共用 `FieldValue` 通道。注意属性的推导**不做"未知 4 字节当枚举"的兜底**——属性值在 getter 的线程局部槽位里，没有 `size` 可交叉验证，名字不认识就必须 `Unknown`。
- **`std::string` 不能用 `memcpy` 写回**。`WriteRawValue` 按 kind 分派到真正的赋值，而不是"取临时量再 memcpy"——后者覆盖已构造的 `std::string` 会泄漏其堆缓冲区且是 UB。

- **测试**：新增 `Tests/test_field_kind.cpp`，21 个用例 / 280 条断言。最关键的一条是**访问器与 `GetFieldPtr` 直读逐字段对拍**——访问器走成员指针、`GetFieldPtr` 走扫描器报告的 offset，两条路若分叉，序列化会读写到**别的字段**（不崩溃、不报错、只是数据静默错位），这是本次重构最隐蔽的风险点。总数从 95 用例 / 727 断言升至 **116 用例 / 1007 断言**，MSVC 与 MinGW 双工具链各跑一遍全绿。
- **`.scene` 行为等价性经真实文件验证**：加载 `Runtime/Scenes/Preview.scene` 后重新序列化，与原文件逐字段比对一致（组件顺序按类型名排序是 Plan 0 的既有行为，加载按名查找，无功能影响）。

**1.5 落地记录：检查器迁移，以及它顺带解决的三个问题**

`Prefab` / `SceneSerializer` 在 1.4 就已经改完，1.5 的实际工作全在 `Editor/inspector.cpp`。这一处改动的收益比预期大，因为它不只是"换个读写入口"：

- **`UndoStack` 不需要改**。原计划把它列为迁移对象，但它的快照来自 `SceneSerializer::toJson`——序列化层在 1.4 已经改完，撤销栈拿到的是同一份 JSON。它的 `SnapshotFn` 签名（`std::function<nlohmann::json()>`）与字段访问器毫无交集，强行引入 accessor 只会增加一层无意义的间接。**"改走 accessor"这个目标对它是空操作**，1.5 未触碰该文件。

- **两份逐行重复的字段编辑器合并成一份**。此前 `addFieldRow`（组件页）与 `addSystemFieldRow`（系统页）是两份几乎逐行相同的实现——同样的 `if (typeName == "float")` 链，同样的 `reinterpret_cast` + `GetFieldPtr`，只差宿主类型是 `Component*` 还是 `System*`。合并方式不是模板化（那会让 `onFieldChanged` 的分派散到调用点），而是引入 `FieldHost` 结构体把宿主抽象成 `void*` + 三个回调（`notifyChanged` / `onEditBegin` / `onEditCommit`）。**系统页与组件页从此共用同一个 `switch (effectiveKind())`**。

- **属性行不再是一套独立控件**。`addPropertyRow` 此前有自己的一份类型分支，且只支持 `float` / `int` / `bool` / `std::string`——`Vector2`、`Color`、枚举属性**根本没有控件**，只能显示 `<Type>`。现在把 getter/setter 包成一个**虚拟 `FieldInfo`**（`read` 走 `prop.getter` + `ReadRawValue`，`write` 走 `WithRawValue` + `prop.setter`）交给同一个字段编辑器，**属性自动获得字段的全部控件类型**。

- **补上了三类此前没有控件的字段**：`Color`（`QColorDialog` + 按亮度自动切换文字颜色的色块按钮）、`Int64`/`UInt32`/`UInt64`（`QSpinBox` 只有 `int` 宽，装不下 `int64` 与 `uint32` 上界，改用带正则校验的 `QLineEdit`）、`Rect`（四分量 SpinBox）。`Double` 也从"落到 `float` 分支"改成了独立分支（原实现会把 `double` 字段按 `float` 的 3 位小数精度显示）。

- **未注解的枚举从"只读展示"变成可编辑**。此前只有带 `SHIT_ENUM` 常量表的枚举才渲染下拉，`TextAnchor`、`RigidBody2D::Type` 这类未注解枚举落到兜底分支显示 `<TextAnchor>`。现在 `FieldKind::Enum` 无常量表时退化为按底层 `int32` 编辑的 SpinBox——比只读有用，且宽度由 `kind` 保证，同样安全。

- **`RefFieldWidget` 的宿主类型从 `Component*` 放宽到 `void*`**。它的读写此前是 `memcpy(m_field.GetFieldPtr(m_obj), &uuid, 8)`，现在走 `ReadValue` / `WriteValue`。这不只是洁癖：托管组件的引用字段值不在 C++ 对象内存里，走访问器后**这个控件对托管组件直接可用**。同时新增 `sceneOwner` 参数与宿主对象分离——系统字段没有场景归属，传 `nullptr` 时控件退化为只读显示。

- **只读判定加了一条来源**。此前只看 `FieldMeta::readOnly`；现在 `readOnly = meta->readOnly || !f.write`。少了后半条，无 setter 的属性 / 不透明类型会被渲染成可编辑控件，用户的输入被 `WriteValue` 返回 `false` 后**静默丢弃**——看起来能改，实际改不动，比只读更糟。

**测试**：新增 `Tests/test_inspector_contract.cpp`，6 个用例 / 218 条断言。核心一条是**对引擎里每一个可编解码字段做「读→写→读」全量往返**，要求值逐字节不变（浮点用 `==` 而非 `Approx`——往返是同一个值的搬运，任何偏差都说明读写宽度或类型不对称）。其余覆盖：检查器每种控件产出的 `FieldValue` 形状都能写回真实引擎字段、不可写字段被正确识别、属性代理的读写与 getter/setter 等价、检查器写值路径与序列化路径产出相同状态、枚举字段的当前值必须在常量表里（否则下拉显示假值）。总数从 116 用例 / 1007 断言升至 **122 用例 / 1225 断言**，MSVC 与 MinGW 双工具链各跑一遍全绿。

**1.6 落地记录：容器字段，以及它顺手翻出来的三个坑**

1.6 是三件里唯一真正动引擎内核的一项，也是唯一有**数据迁移风险**的一项。

- **容器不是"新的定长类型"，而是"没有定长表示"**。`FieldKindSize(Container)` 刻意返回 0，`MakeRawFieldAccessors` 因此永远拒绝为容器生成裸内存访问器——这是对的：对 `std::vector` 做 `memcpy` 会双重释放。容器的访问器只能由 `TypeInfoBuilder` 从成员指针安装（那里有完整的编译期类型信息），走真构造/真赋值。

- **标量容器与聚合容器是两条不同的访问器路径**。`vector<int>` 的元素可以直接用 `FieldValueFromNative` 转；`vector<AnimatorState>` 不行——元素的每个成员类型都不同，必须先查到 `TypeInfo` 再逐字段读写。所以拆成 `SetScalarElementAccessors` 与 `SetReflectedElementAccessors`。后者在**每次读写时**按名查 `TypeRegistry`，而不是在注册时缓存 `TypeInfo*`——类型表在热重载时会就地更新内容，缓存指针会指向旧数据。

- **直接嵌套容器刻意不支持**（`vector<vector<int>>` 降为 `Unknown`）。字段只带一层元素描述符（`elementKind` / `elementTypeName`），多层嵌套需要把描述符改成递归结构才能正确编解码。**半支持比不支持更危险**：能读出来、写不回去，数据静默丢失。注意"结构体成员是容器"（`AnimatorTransition::conditions`）**不受此限制**——每个字段自带自己的描述符，层级由 `TypeRegistry` 解析。

坑一：**扫描器在静默丢弃反射头**。`AnimationClip.h` 一直没能生成 `.gen.h`，但它被计入统计的"含反射标记的 28 个文件"里——既没有 error 也没有 gen 输出。根因是它**没有 `#include "../Reflection/Macros.h"`**：`SHIT_REFLECT` 未定义，libclang 把整个文件解析失败，静默跳过。顺带发现扫描命令行也**没有传 `nlohmann/json` 的 include 路径**（该头是唯一直接 `#include <nlohmann/json.hpp>` 的反射头）。两处都补上后 35 个类型全部生成。

坑二：**扫描器一刀切跳过所有模板字段**。1.4 之前这是对的（模板不可序列化），但 1.6 让 `std::vector<T>` 变成一等公民，于是这个过滤器必须放行 `std::vector<...>`。放行后 libclang 给出的类型拼写其实是**完整正确的**（`std::vector<AnimFrame>`），并不是审计 S3 说的"退化成 int"——那条退化只在 libclang 完全解析失败时才出现。

坑三：**`typeid().name()` 在 MSVC 上带 `struct` 前缀**。`FieldInfo::elementTypeName` 若原样保存 demangle 结果，MSVC 下是 `"struct Shit::AnimatorState"`，`TypeRegistry::Get` 查不到 → 容器元素读出来是**空对象**（不崩溃、不报错，所有聚合元素字段消失）。表现是 MinGW 测试全绿、MSVC 全红，极难定位。现在统一存**裸名**（`StripNs` 递归剥 `struct `/`class `/`enum `/`Shit::`），并加了一条 `elementTypeName` 必须能被 `TypeRegistry::Get` 命中的用例锁死。

**1.6 的向后兼容层**（原计划完全没提，但没有它就是丢用户数据）：三处载体退役是**破坏性格式变更**——旧 `.scene` 里是 `m_gridData` / `m_animatorData` / `m_clipsData`，新代码只认容器字段。不做迁移的话，打开旧场景**不报错、不崩溃**，只是动画与瓦片静默消失。迁移放在 `Prefab::FromJson`（序列化层），组件不需要知道旧格式长什么样——否则每退役一处载体，组件类里就永久留下一份历史遗留解析代码。转换后旧键被**删除**，因此再保存写出的就是新格式，迁移只发生一次。实测三个真实旧场景（`TilemapTest` / `AnimatorTest` / `AnimationTest`）全部正确迁移：8×6=48 个瓦片、3 状态/3 参数/4 转换（含 `fromState=-1` 的任意状态转换与全部嵌套条件）、2 个剪辑（含 4 帧序列）逐项完好，且重新保存后旧键彻底消失。

**1.7 落地记录：资产引用只立语义，不动编码**

- **`AssetRef` 的载荷就是 `std::string`**，`FieldValue::kind` 也**返回 `String`**。刻意不在值里打 `AssetRef` 标记：`FieldValue` 是"值"，`AssetRef` 是"字段语义"，后者已由 `FieldInfo::kind` / `FieldMeta::assetType` 承载。若值里也标记，`FieldValueToNative<std::string>`（只认 `String`）会把这些字段的写回全部拒绝——**读得出写不回**，比不标记严重得多。

- **提升由元数据驱动，不是"所有字符串都算资产"**：`TypeInfoBuilder::Register<T>()` 里扫一遍 `FieldMeta::assetType`，非 `None` 才把 `kind` 提成 `AssetRef`。`UIText::m_text`（纯文本）仍是 `String`，它自己的 `m_fontPath` 才是 `AssetRef`——这条有专门用例。

- **检查器改为"声明优先、命名兜底"**：`pathSpecForAssetType` 先看注解，没有才退回 `pathSpecForFieldName` 的名字关键字猜测。这是把"猜"换成"声明"的实际收益：字段改名（`m_faceImage`）不再让控件从"拖拽 + 浏览"退化成纯文本框。

- **`assetType` 直接写进 `.gen.h`**（扫描器原样透传结构化 `SHIT_META`），因此已标注的 5 个字段：`SpriteRenderer::m_texturePath`、`Tilemap::m_texturePath`、`AudioSource::m_audioPath`、`UIText::m_fontPath`、`UITextInput::m_fontPath`。

**1.8 落地记录：控件注册表，以及它顺手修掉的一个撤销缺陷**

- **`switch` 链变成运行时表**：新增 `Editor/fieldwidgets.{h,cpp}`，`registerFieldWidget(kind, factory)` → `fieldWidgetFactoryFor(kind)`。检查器里再也没有 `switch` / `case`——它只构造一个 `FieldEditContext`（已封装好 `write` / `mutate` / `commit` 三个动作）然后查表。1.7 的 `AssetRef` 与 1.6 的 `Container` 控件都是**各注册一行**接进去的，检查器一行没改——这就是 1.8 的验收标准本身。

- **为什么把 `write`/`mutate`/`commit` 预封装而不是让工厂自己拼**：三者都夹着撤销栈的 begin/commit 与宿主 `onFieldChanged` 通知，顺序错了就是"改了值但撤销栈没拍到改前状态"或"引擎状态没重建"。这类时序只应写一次。

- **顺手修掉一个既有缺陷**：`RefFieldWidget` 此前在 `m_field.WriteValue(...)` **之后**才调 `onChanged()` 发撤销信号，于是撤销栈的 before 快照拍到的是**改后**状态，begin 与 commit 相等 → **组件引用字段的修改从来不进撤销栈**。现在改为经 `ctx.write`（begin 在写值前），引用字段的修改可以正常 `Ctrl+Z` 了。这不是 1.8 的目标，是重构时被迫看清时序才发现的。

- **容器控件刻意是只读摘要**（`N 个元素: a, b, c …`）。可编辑的列表 UI 需要"增删元素 + 逐元素展开表单"，那不是 `QFormLayout` 一行能容纳的东西（Unity 用的是可折叠 ReorderableList）。刷图/剪辑这类实际编辑已有专用面板（视口刷图工具 / AnimationDock / AnimatorDock）。**关键是绝不渲染成可编辑控件**：容器没有定长载荷，写回要整段替换，让用户在单行文本框里编辑 JSON 会绕过所有校验。

**1.6/1.7/1.8 的测试**：新增 `Tests/test_container.cpp`（16 用例），覆盖容器 kind/访问器、旧载体字段已移除、标量元素类型、聚合元素逐字段编解码、嵌套容器（转换条件）、Animator 三张表整体往返、AnimationComponent 剪辑往返（含帧数组）、拒绝形状不匹配 JSON、空容器往返、元素类型名跨编译器稳定、以及完整的旧格式迁移组（含"迁移后旧键消失"与"损坏载体不崩溃"）。另在 `test_field_kind.cpp` 补 4 条 `AssetRef` 用例，在 `test_field_codec.cpp` 补 2 条容器往返用例。总数从 122 用例 / 1225 断言升至 **144 用例 / 1615 断言**，MSVC 与 MinGW 双工具链各跑一遍全绿。


**1.6 留下的 3 处 `typeName ==` 不是白名单回潮**：`Prefab.cpp` 的迁移层里有 `typeName == "Tilemap"` / `"AnimationComponent"` / `"Animator"` 三处比较。它们与 1.4 删掉的两份重复白名单**性质不同**：那两份回答的是「这个字段怎么读写」（每加一种字段类型都要改，必须收敛到 `FieldKind`），这三处回答的是「这个类型**曾经**用过什么旧键名」（一次性历史事实，不会随新字段类型增长）。把它塞进 `FieldKind` / `FieldMeta` 反而更糟——引擎内核会永久携带一份只服务旧存档的迁移表。**迁移层是唯一应该知道旧格式的地方**，组件与 `FieldKind` 都不该知道。（另有 `inspector.cpp` 的两处 `TransformComponent`/`CameraComponent` 比较，见上面 1.5 的说明，那属编辑器策略。）

**1.6 未做的事**：`vector<vector<T>>`（直接嵌套容器）不支持，理由见上。真要支持需要把元素描述符改成递归结构，届时 `FieldInfo` 会多一个指向自身的子描述符——留到有实际需求时再做。

**1.5 未做的事**：`Editor/inspector.cpp` 仍有两处 `typeName == "TransformComponent"` / `"CameraComponent"` 比较（`removeComponentFromObject` 里的基础设施拒删判断）。这不是类型白名单——它是**编辑器策略**（哪些组件不允许移除），不是"这个字段怎么读写"。等 1.8 的控件注册表落地时可以顺带做成策略表，但不应为了"消灭字符串"而把它硬塞进 `FieldKind`。

### Phase 2 · 稳定 C ABI（2–3 周）— C# 基石 ③

> **进度（2.1–2.4 已完成）**：`Engine/include/ShitEngine/CApi/ShitApi.h` 已交付并落地，
> 共 85 个函数覆盖 `Log` / `Time` / `Input` / `Scene`（含系统注册）/ `GameObject` /
> `Component` / `Transform` / `Renderer` / `SpriteRenderer` / `AudioSource` /
> `RigidBody2D` / `Resource`。`Tests/capi_smoke.c` 由**C 编译器**（`-std=c11` /
> MSVC `/TC /std:c11`）编译并链接进 `ShitEngineTests`，约 190 条断言，
> MinGW Debug/Release 与 MSVC Debug 三配置全绿（146 用例 / 1627 断言）。
> 已做**负向验证**：往头里注入一行 `namespace X {}`，C 编译单元立刻报
> `unknown type name 'namespace'` —— 这就是「头文件真的是 C」的自动化保证。
> 2.5（`PluginManager` 允许只依赖 C ABI 的插件）保持 ⬜：它是可选的回溯改造，
> 而 C# 侧（Phase 3.1）根本不走 `PluginManager` 的 C++ 插件路径。

| # | 动作 | 状态 |
|---|------|------|
| 2.1 | 新增 `Engine/include/ShitEngine/CApi/ShitApi.h`，`ShitApiTable` + 版本协商（只追加不改布局） | ✅ **完成** |
| 2.2 | 实现第一批函数：`Log / Time / Input / Scene / GameObject / Component 查询与增删 / Transform` | ✅ **完成** |
| 2.3 | 第二批：`Sprite / Audio / Resource / Physics 查询 / EventBus` | ✅ **完成**（`EventBus` 刻意不做，见下） |
| 2.4 | 一个 C 编译的冒烟测试（`tests/capi_smoke.c`，`-std=c11` 编译 → 必须能过，证明头文件真的是 C） | ✅ **完成** |
| 2.5 | **回溯改造**：`PluginManager` 允许「只依赖 C ABI」的插件（可选，C++ 插件保持不变） | ⬜ 待做（可选） |

**验收**：纯 C 编译的测试程序能创建对象、读 Time、设 Transform、打日志。 — ✅ 已达到

**注（2.1–2.4 实际落地时的四处细化）**：

1. **`EventBus` 明确不做，而不是推迟。** 本节原表把 `EventBus` 列进 2.3。跨语言
   发布/订阅需要事件类型注册 + 载荷编解码 + 生命周期/退订语义，本质是一套**独立的
   跨语言消息 ABI**，与引擎的 `EventBus`（`std::type_index` 键 + 模板 `Subscribe`）
   是两套模型。现在塞一个 `Shit_EventBus_Publish(name, json)` 会造出与引擎
   `EventBus` **并行**的第二个事件系统，然后两套长期共存——这正是 §7 第 4 条
   「不要做的事」的形态。脚本层现在有两条等价路径且都不需要新 ABI：直接调组件
   API 改状态，或由宿主在引擎侧 `EventBus` 回调里转发。真正的跨语言事件留到
   Phase 4.x（与资产数据库同期，那时才需要统一的消息编解码）。
2. **句柄必须单调、永不复用，因此 `GameObject` 新增了 `m_uuid`。** 组件本来就有
   `Component::getUuid()`（随机 64 位，随 `.scene` 落盘），可以直接当句柄；对象
   原来没有持久 ID，而**不能用 `GameObject*`**——分配器会复用刚释放的地址，
   已销毁对象的旧句柄会在新对象占用同一地址后**静默**指向新对象。这是「静默串
   身份」的典型形态，与 `typeId` 要解决的 `std::type_index` 问题是同一类。
3. **句柄 → 指针用「现查」而不是「反向表」。** 反向表必须在对象销毁的**每一处**
   同步擦除（本项目有 5 条销毁路径），漏一处就是可解引用的悬垂指针；现查没有需要
   维护的状态，于是不存在「漏清理」这种 bug。代价是每次调用一次线性扫描——对象数
   千级、调用只在跨边界处发生，可接受。顺带新增 `Scene::collectGameObjects()`，
   让解析覆盖延迟添加队列（否则运行态刚建的对象整整一帧都判为已销毁）。
4. **枚举接口用「填调用方缓冲区」而不是 `Count` + `At(i)`。** 后者每取一个元素都
   要重新定位，全量枚举退化成 O(n²)——刷图游戏上千对象每帧枚举一次就是实打实的
   卡顿。填缓冲区的形状顺便给出**快照**语义，从 API 形状上杜绝「边遍历边删」。
   字符串类输出本身就是两趟协议（长度查询 → 填充），两者形状因此一致。


### Phase 3 · 托管宿主 + 最小可用 C#（3–4 周）

> **进度（3.1–3.6 全部完成，含 3.4 的编辑器集成与导出链）**：C# 脚本**已在真实 CLR 里端到端跑通** ——
> `Tests/scripthost_e2e.c` 用 C 编译器编译并跑 53 项断言，覆盖「加载宿主 → boot CoreCLR →
> 加载脚本程序集 → 类型枚举 → 描述符 JSON 形状 → 创建实例 → 派发 OnStart/OnUpdate/OnFixedUpdate
> （含 fixedDt 传参）→ 逐种 `FieldKind` 的 JSON 往返 → 销毁」整条链路，
> MinGW Debug/Release 与 MSVC Debug 三配置全绿。
>
> 落地形态与本文档 §4 的规划一致，但**放弃了「复用 PluginManager」那个设想**（理由见 3.1 行）。
> 关键新增：`Engine/include/ShitEngine/CApi/ShitScriptHostApi.h`（反向 C 表）、
> `Engine/include/ShitEngine/Scripting/{ScriptBridge,ManagedComponent}.h`、
> `Scripting/src/ShitScriptHost.Native/`（原生 hostfxr shim）、
> `Scripting/src/ShitScriptHost.Managed/`（托管宿主）。
>
> **3.2 带来一处必须知道的重构**：`Component` 新增虚函数 `getTypeInfo()`，
> 引擎 4 处 + 编辑器 5 处的 `TypeRegistry::Get(typeid(*comp))` 全部改走它。
> 原因：`ManagedComponent` 是一个 C++ 类服务 N 个托管脚本类型，RTTI 只会给出
> `"ManagedComponent"` —— 不改就是「同对象挂两个脚本时后者静默覆盖前者」+
> 「`.scene` 里托管组件的类型名丢失、重开场景字段全丢」。
>
> `Scripting/` 下已交付托管侧 SDK（`ShitEngine.Scripting`，`net10.0`），
> 含 `ScriptBehaviour` 全部生命周期钩子、`[Export]` / `[ScriptComponent]` / `[NativeComponent]`
> 特性、`ExportScanner`（`[Export]` → 可直接填 `TypeInfo` 的描述数据）、
> `GameObject`/`Component`/`Transform`/`ComponentRef<T>`/`Scene`/`Time`/`Input`/`Debug`
> 托管包装、`ScriptDispatcher`（异常隔离 + 连续失败熔断），以及 109 个 xunit 用例
> （含 `FieldKind`/`AssetType`/`KeyCode` 数值与 `Vector2`/`Color`/`Rect` 布局的跨语言契约断言）。
> 托管侧代码当前仍无一处 P/Invoke——跨语言边界的全部不确定性被关在
> `Runtime/Backends.cs` 的四个接口里。
>
> **Phase 2.1–2.4 已落地**，`ShitApi.h` 就是那四个接口的实现依据：`IWorldBackend`
> 对应 `Scene_*` / `GameObject_*` / `Component_*` / `Transform_*`，`ITimeSource` 对应
> `Time_*`，`IInputSource` 对应 `Input_*`，`ILogSink` 对应 `Log_Write`。
> 也就是说 3.1 的工作量现在只剩「hostfxr 初始化 + 把这 85 个函数指针转成托管
> delegate + 实现四个接口」，**上层门面与脚本 API 一行不改**。
> 代码规范与全部命名决策理由见 `Scripting/CONVENTIONS.md`。

| # | 动作 | 验收 | 状态 |
|---|------|------|------|
| 3.1 | `ShitScriptHost.dll`：hostfxr 初始化、程序集加载、导出反向 ABI 的 13 个函数、异常 → `ST_CORE_ERROR` 回传 | 能被现有 `PluginManager` 当插件加载 | ✅ **完成**：原生 nethost shim（`Scripting/src/ShitScriptHost.Native/`）+ 托管宿主（`Scripting/src/ShitScriptHost.Managed/`）；**不复用 PluginManager**（见下注） |
| 3.2 | `ManagedComponent`（`Behavior` 子类 + `GCHandle`）+ `ScriptTypeRegistry`（托管类型 → `TypeInfo`，字段走 accessor） | `Add Component` 菜单出现 C# 类型 | ✅ **完成**：`ManagedComponent` + `ScriptBridge`（描述符→`TypeInfo` 翻译 + accessor 安装）；**新增 `Component::getTypeInfo()` 虚函数**（见下注） |
| 3.3 | `ShitEngine.Scripting.dll`：`ScriptBehaviour` 基类、`OnStart/OnUpdate/OnFixedUpdate/OnCollision*`、`[Export]`、`GetComponent<T>()`/`Instantiate`/`Destroy` 托管包装 | 见下 | ✅ **完成**：`Scripting/`（109 用例绿，零警告） |
| 3.4 | 编辑器：`.csproj` 模板 + `ScriptBuilder` 分流（`detectToolchain` 加 `dotnet` 分支）+ `Project` 脚本类型字段 + `.cs` 资产图标 | `Ctrl+B` 编译 C# | ✅ **完成**：`Project::ScriptLanguage` + 两套模板 + `ScriptBuilder::buildCSharp()` + `.cs` 图标；语言**只在创建时可选** |
| 3.5 | 热重载：collectible `AssemblyLoadContext` 卸载 + 场景快照恢复（复用 `preview.cpp:199-272` 的流程骨架） | 改代码 → 场景对象位置不丢 | ✅ **完成**：`ScriptBridge::ReloadWithSceneBarrier()` 三步编排 + `EnginePreview::reloadManagedScripts()`；**保留场景对象**（与 C++ 插件热重载相反） |
| 3.6 | 导出：`gameexporter` 加「程序集 + .NET 运行时」装配；`collectSdkBinaries` 扩展 | 导出包双击可跑 | ✅ **完成**：`collectDotnetPayload()` 收程序集+依赖+runtimeconfig+deps.json + 自包含运行时（+60MB）+ `scriptAssembly` 键 |

**注（3.1 / 3.2 / 3.5 / 3.6 实际落地时的五处关键决策）**：

1. **不复用 `PluginManager` 加载托管宿主**（推翻 §4 第 2 条的设想）。
   本文档原文说「`ShitScriptHost.dll` 实现同样 4 个导出函数，加载/卸载/来源标记零改动」。
   落地时放弃，因为那条路会把**两种完全不同的东西**塞进同一个抽象：
   C++ 插件是「DLL 里 `RegisterPluginTypes()` 在引擎进程内直接调 `TypeRegistry::Register`」；
   托管宿主是「类型定义在 CLR 里、factory 必须回调 `Host_CreateInstance`，而且类型
   **本来就不在引擎的 TypeRegistry 里** —— 需要先问宿主『你有哪些类型』再翻译成 `TypeInfo`」。
   后者是一段引擎必须主动执行的**注册流程**，不是一次 DLL 回调。强行合并的后果是
   `PluginManager` 里出现「如果这个插件是托管的就…」的分支，而那个分支做的事
   （描述符翻译、访问器安装）与插件加载毫无关系。分开之后两边各自简单：
   `PluginManager` 一行不改，`ScriptBridge` 只管托管。共享的只是最底下 30 行 LoadLibrary 包装。

2. **`Component::getTypeInfo()`：一个必须做的重构，否则 3.2 不可能对**。
   `ManagedComponent` 是**一个 C++ 类服务 N 个托管脚本类型**（`Player` / `Enemy` / `Bullet`…）。
   若类型身份仍由 `typeid(*comp)` 决定，三条同时坏掉：
   ① 所有脚本拿到同一个 typeId → `GameObject` 的组件容器是 `unordered_map<typeId, …>`，
   同一对象挂第二个脚本时**前者被静默替换**（无报错、行为全错）；
   ② `.scene` 里托管组件的 `type` 写成 `"ManagedComponent"` → 重开场景脚本全变基类、
   `[Export]` 字段一个都恢复不出来；
   ③ 检查器按 `ManagedComponent` 的字段集渲染，而不是脚本自己的 `[Export]`。
   解法：`Component` 加虚函数 `getTypeInfo()`（默认 `TypeRegistry::Get(typeid(*this))`，
   对原生派生类自动正确），`ManagedComponent` 覆写返回脚本自己的 `TypeInfo`。
   **引擎 4 处 + 编辑器 5 处**调用点全部迁移。下游完全看不出差别 ——
   与 `FieldInfo::read/write` 访问器消掉「原生/托管」差异是同一个手法。

3. **字段值走 JSON，不设计跨语言 `ShitValue` 联合体**。
   `.scene` 本来就是 JSON，而 `FieldCodec` 已经把「`FieldValue` ↔ JSON」的每一种 kind
   写过一遍并被测试钉住。再造一个跨语言变体类型等于把那张验证过的映射表**手抄第二遍**，
   而「两份实现慢慢漂移」正是 Phase 1 花整轮删掉的东西（`AUDIT.md` S3/S7/S8）。
   代价是编解码开销，但它**不在每帧热路径上**：钩子是纯函数调用，
   只有检查器回读与场景存盘走 JSON。真成瓶颈时正确做法是给**标量**追加一组
   专用快速函数在表末尾（只追加的规则让这条路一直敞着），而不是现在为它设计新结构。

4. **热重载的屏障与 C++ 插件**相反**：保留对象，只释放 `GCHandle`**。
   C++ 插件热重载的屏障是「销毁场景对象」（组件的 vtable 在 DLL 里，`FreeLibrary` 后虚调用即 UAF）。
   托管脚本的 `ManagedComponent` 是引擎 DLL 里的**真 C++ 对象**，销毁它等于丢掉场景数据
   （位置、已改字段）—— 那正是 3.5 验收明确要求**不能**发生的事。
   托管侧真正的屏障是 `GCHandle`：旧程序集一卸载，它指向已解除映射的代码。
   所以顺序是「保留对象 → 每个组件释放托管实例 → 卸载/重载程序集 → 重建实例」，
   封在 `ScriptBridge::ReloadWithSceneBarrier()` 里，因为顺序写反就是 UAF，
   而「记住三步顺序」不该是每个调用方的负担。

5. **端到端验证必须由 C 写、且允许 SKIP**。
   `Tests/scripthost_e2e.c`（53 项断言，**C 编译器编译**）在真实 CLR 里跑完整链路。
   用 C 而不是 C# 写：它验证的是**跨语言边界**，用 C# 写会绕开边界
   （那只能证明「托管逻辑对」，证明不了「原生能调到它」）。
   与 `scripthost_smoke.c`（只验证 CLR 能否 boot）分开，失败时能一眼区分是哪一层。
   两者都允许 **ctest SKIP（返回码 77）**：没有 .NET 的机器上宿主起不来是
   **设计好的降级路径**（引擎必须能在纯 C++ / headless / CI 环境下工作），不是缺陷 ——
   把它们判红只会训练人忽略红色。

**注（3.3 实际落地时的两处细化）**：

1. **钩子名定为 `OnStart` / `OnUpdate` / `OnFixedUpdate` / `OnCollisionEnter|Stay|Exit`。**
   本节原文写的是小写 `onStart/onUpdate/...`；实现时确定为 **PascalCase**——C# 的公开成员
   必须是 PascalCase（这是 C# 语言惯例里唯一没有争议的一条），而**语义与调用时机与 C++
   一字不改**，跨语言只改大小写。理由见 `Scripting/CONVENTIONS.md` §4。
2. **`Instantiate` 退到 3.4 之后再补。** 3.3 交付的是 `Scene.CreateGameObject` /
   `GameObject.Destroy` / `AddComponent<T>` / `GetComponent<T>`；`Instantiate(prefab)` 需要
   先有 3.4 的脚本工程与 `.prefab` 资产路径约定，提前做会得到一个没有调用者的 API。

**C# 字段标记的命名决策：用 `[Export]`，不用 `[SerializeField]`**

Unity 的 `[SerializeField]` 语义是**给私有字段破例**（public 字段本来就自动序列化，opt-out），Godot 的 `[Export]` 语义是**唯一的序列化入口**（opt-in）。我们的托管侧必须是 opt-in——C# 对象里有一堆绝不该进 `FieldInfo` 的东西：自动属性的 `<Speed>k__BackingField`、`GCHandle`、缓存字典、委托、事件订阅。照搬 `SerializeField` 这个名字会与语义直接矛盾。

配套约定（写进 `ShitEngine.Scripting` 的公开 API）：

```csharp
// 一个特性覆盖整个 FieldMeta，不学 Godot 拆成 ExportRange / ExportGroup / ExportTooltip
//（GDScript 注解能力有限才需要拆；C# 特性有命名参数）
[Export(DisplayName = "移动速度", Min = 0f, Max = 20f, Step = 0.1f,
        Tooltip = "像素/秒", Group = "Movement", Unit = "px/s")]
public float Speed { get; set; }        // 属性与字段都支持——C# 侧两者都是成员

[Export] public int Lives = 3;          // 字段同样合法（无参用法）
[Export(ReadOnly = true, SerializeAlways = true)] public string Carried;  // 载体字段语义对齐 SHIT_META
```

- **字段与属性都支持**：`FieldInfo::read/write` 的 accessor 本来就是委托，C# 属性天然对应 getter/setter，只支持字段会逼用户写公开字段。
- **命名参数与 `FieldMeta` 一一对应**：`DisplayName` / `Tooltip` / `Min`+`Max`（→ `RangeMeta`）/ `Step` / `Group`（→ `FieldMeta::category`）/ `ReadOnly` / `SerializeAlways` / `Unit` / `AssetType`（→ `FieldMeta::assetType`，1.7）。
- **命名冲突已核实无风险**：`SHIT_EXPORTS`（`Core.h:6`）是 C++ 编译宏、`ExportDialog`/`GameExportOptions`/`exportGame` 是 Editor 的 Qt 代码，与 `ShitEngine.Scripting.dll` 里的 C# 特性跨语言、跨程序集、跨命名空间，零交集。唯一理论风险是 .NET MEF 的 `System.ComponentModel.Composition.ExportAttribute` 造成 `using` 二义性，游戏项目不会引入 MEF，可忽略。

**上线后的实际签名（3.3 落地，与上文规划的差异见下表）**：

| 规划里写的 | 实际实现 | 原因 |
|------------|----------|------|
| `Category` | **`Group`** | 目标是让 C# 参数名与 C++ `FieldMeta` 的**概念**对齐（`category` 字段），而 `Category` 在编辑器语境里更像「组件分类」（`[ScriptComponent(Category=...)]` 用了这个名字），两个概念分给两个特性、不重名 |
| `onStart` / `onUpdate` / `onFixedUpdate` / `onCollision*` | **`OnStart` / `OnUpdate` / `OnFixedUpdate` / `OnCollisionEnter|Stay|Exit`** | C# 公开成员必须 PascalCase（唯一无争议的惯例）；**语义与调用时机与 C++ 一字不改** |
| `Instantiate` | 推到 3.4 之后 | 需要先有脚本工程与 `.prefab` 资产路径约定；提前做会得到一个没有调用者的 API |
| — | **新增 `[ScriptComponent]`** | 类型级标记（对应 C++ 的 `SHIT_REFLECT` + `SHIT_REFLECT_BODY` 组合）：声明「我是可注册的组件类型」，与成员级的 `[Export]` 分工 |
| — | **新增 `[NativeComponent("CameraComponent")]`** | 托管包装类 ↔ 引擎组件的映射必须**显式声明**，不能靠同名约定：`Camera`↔`CameraComponent` 猜不出来，而 `SpriteRenderer`↔`SpriteRenderer` **恰好猜中比猜错更危险**（改个类名就静默失效） |

**Phase 3 唯一验收标准（Unity 等价物）**：
> 在编辑器里新建 `Player.cs` → 写好 `OnUpdate` 左右移动 → 挂到对象上 → **检查器的「速度」字段可编辑** → 播放态按 A/D 移动 → 保存场景 / 重开场景字段不丢 → 改 `Player.cs` 按 `Ctrl+B` 热重载，**场景里的对象位置与已改字段不变** → 导出绿色包双击运行结果一致。

这一条走通 = 你的引擎在**工作流层面**就是「Unity 式」了，剩下的都是加功能。


#### 收尾阶段修掉的 6 个缺陷（值得单独记，因为它们都是"测试全绿但链路是断的"）

3.1–3.6 的实现在提交时**单元测试全绿**（`scripthost_e2e.c` 53 项断言跑真实 CLR）。
后来在真机上装配完整导出包并运行 `ShitRuntime.exe`，连着暴露出 6 个缺陷。它们的共同
成因值得记住：

**`scripthost_e2e.c` 走纯 C 路径，绕开了 Editor 与 Runtime。** 它验证的是"宿主 DLL
本身能用"，而"编辑器/游戏能用"是另外两条链路。测试绿 ⊆ 能力存在，不等于链路通。

| # | 缺陷 | 症状 | 为什么测试抓不到 |
|---|------|------|-----------------|
| 1 | 编辑器**从未调用** `loadManagedScripts()`（全仓零调用点） | 编辑器里 C# 脚本完全不跑 | E2E 直接调宿主，不经 Editor |
| 2 | `Runtime` 从不加载 C# 宿主 | 导出的游戏里脚本完全不跑 | E2E 不经 Runtime |
| 3 | 托管字段 `.scene` 往返静默丢值 | 重开场景字段变回默认值 | E2E 不经过 `Prefab::apply` |
| 4 | 导出用 `pluginDllPath()` 找 C# 程序集（恒为空） | C# 项目永远无法导出 | 导出路径无自动化测试 |
| 5 | SDK 没装 `ShitEngine.Scripting.dll` 到 `lib/dotnet/` | 新建 C# 项目 `dotnet build` 直接失败 | 安装布局无自动化测试 |
| 6 | 导出包缺宿主 3 个文件 + `nethost.dll` | 双击后进程立刻退出 / `LoadLibrary` 报 126 | 同上 |

**教训（已落到实现里）**：

- **"宿主可用"与"链路可用"是两件事。** 前者靠 C ABI 层测试，后者只能靠端到端跑
  真实产物。这次的做法是：装配真实导出包（SDK bin + 宿主四件套 + `nethost.dll`
  + 脚本程序集 + 自包含 .NET）并运行 `ShitRuntime.exe`，用探针脚本把值打到日志里。
- **缺文件必须硬失败，不能降级。** 写了 `scriptAssembly` 就说明游戏靠脚本跑；
  静默跳过得到"游戏启动了、画面在、但什么都不发生"，用户无法推断出"导出包不完整"。
- **错误码 126 是 Windows 最难查的一类。** 它既不说是哪个依赖缺失，也不区分
  "文件不存在"与"依赖不存在"。所以导出时逐个校验文件名并明确报出缺哪个。
- **托管组件的字段"在别处"这件事会产生时序矛盾**：`Prefab::apply` 先写字段后挂载，
  而托管实例挂载后才创建。原生组件没有这个第二层，因此这类问题只会在 C# 侧出现，
  靠 C++ 侧的经验推断不出来 —— 修法是"写入入队 + 实例建成后重放"，并由
  `Tests/test_managed_scene_roundtrip.cpp`（不依赖 .NET）钉住队列语义。

### Phase 4 · 对齐 Unity 的其余轴（C# 不再是阻塞之后）

| # | 动作 | 对应轴 |
|---|------|--------|
| 4.1 | 资产数据库：GUID + `.meta` + 引用重写（`FieldKind::AssetRef` + `FieldMeta::assetType` 已留口，见 1.7） | 5 |
| 4.2 | 撤销栈从「整场景快照」→「动作式记录」（`Undo.RecordObject` 等价物） | 7 |
| 4.3 | 检查器增量刷新（现在每帧全量回读，脚本组件多了会明显卡） | 7 |
| 4.4 | 渲染后端抽象（`IRenderBackend`），为将来换后端留口 | 8 |
| 4.5 | Profiler / 帧调试（最基础的：每系统耗时、GC 分配） | 9 |

---

## 7. 不要做的五件事（都是看起来合理、实际会拖死进度的）

1. **❌ 先做 C# 绑定再改 §3.1/§3.2**。会得到一套「C# 专用影子模型」，然后两套并存，最终维护成两个引擎。
2. **❌ 一开始就做 NativeAOT + CoreCLR 双轨**。双轨的 CI/打包成本翻倍，而收益（导出体积）可以后补。
3. **❌ 为 C# 重写编辑器**。现有检查器只要 §3.2 落地就能直接显示 C# 字段，重写是纯粹的浪费。
4. **❌ 引入完整的 ECS**。你的对象模型（GameObject + Component）是对的，Unity 自己也没在 GameObject 层用 ECS。ECS 是性能优化手段，不是架构目标。
5. **❌ 在没有测试的情况下动 §3.1 / §3.2**。要改的是对象身份与序列化内核，全引擎 + 全编辑器 + 全部历史 `.scene` 都依赖它。Phase 0 不是可选项。

---

## 8. 与既有两份文档的关系

| 文档 | 定位 | 与本文档的关系 |
|------|------|---------------|
| `AUDIT.md` | **缺陷清单**（按严重度分级的具体 BUG） | 本文档引用它的编号（S3/S5/S7/S8 等），但不重复列举 |
| `Editor/ROADMAP.md` | **编辑器功能路线**（P1–P34 的功能清单） | 本文档的 Phase 3.4 会插入编辑器任务，其余正交 |
| `Scripting/CONVENTIONS.md` | **托管侧代码规范**（C# 命名/生命周期钩子/序列化标记的全部决策理由 + 与 Unity/Godot 的差异表） | Phase 3.3 的配套文档；本文档 §Phase 3 只写「为什么这么定」，细节在那边 |
| `ARCHITECTURE_ROADMAP.md`（本文） | **架构演进路线**（为 C# 铺路的结构性改动） | 前两者的前置/并行项 |

---

## 9. 明天就能做的三件小事（各 ≤ 半天，零架构风险）

1. **跑一遍 `ctest`**，确认 Phase 0 的测试在你本机是绿的（`ctest --test-dir out/build/x64-debug --output-on-failure`）。
2. **补 `.anim` 往返测试**——这是 Phase 0.2 唯一还缺的一块，`.anim` 是双真值事故（`AUDIT.md` Critical×2）的发生地，值得一条用例钉死。
3. **给 `TypeRegistry::Get` 加一个「未注册类型」的 WARN**（现在静默返回 nullptr，插件类型名拼错时排查成本很高）。

---

## 附：C# 落地风险登记

| 风险 | 影响 | 缓解 |
|------|------|------|
| **GC 停顿** | 托管堆分配触发 GC 时帧时间抖动 | 热路径（`OnUpdate` 每帧）避免装箱/闭包；`FieldValue` 在 C++ 侧是值语义（`std::string` 除外，但它不在每帧路径上） |
| **托管/原生对象生命周期错配** | C# 对象被 GC 回收而原生组件还在引用 → UAF | `ManagedComponent` 用 `GCHandle.Alloc(..., GCHandleType.Normal)` 强引用，`onDestroy` 里 `Free()`；**绝不**用 `Weak` |
| **ALC 卸载不彻底** | 热重载几次后内存持续增长（旧 ALC 无法回收） | collectible ALC + 卸载前清空所有静态引用；用 `dotnet-counters` 验证 ALC 数量 |
| **跨线程调用** | 引擎是单线程的，托管 `async`/`Task` 会破这个假设 | 宿主入口线程断言；`ScriptBehaviour` 不暴露任何 `async` API（3.3 已落实：`Scripting/` 里零 `async`/`Task`/`Thread`） |
| **异常穿透** | C# 异常跨 P/Invoke 边界 = 进程崩溃 | 所有托管回调入口 try/catch → `ST_CORE_ERROR`，绝不外泄（3.3 已落实：`ScriptDispatcher.Invoke` 是唯一入口，且带连续失败熔断——否则必崩脚本会每帧刷一条堆栈，磁盘几小时就满、真实第一条错误被淹没） |
| **静默串类型** | `FieldKind` 枚举在两边数值不同步 → 检查器显示错控件、序列化按错宽度读写（**无任何编译错误可依赖**） | `CrossLanguageContractTests` 逐个写死 `FieldKind`/`AssetType`/`KeyCode` 的数值 + `Vector2`/`Color`/`Rect` 的 `Marshal.SizeOf` 布局断言（3.3 已落实，C++ 侧加一项而托管侧忘改时会立刻红） |
| **调试体验** | 无法在 C# 里断点调试 | Phase 3 后期接 `vsdbg` / `netcoredbg`，或至少保证异常栈完整回传 |
| **导出体积** | CoreCLR 自包含 ≈ +60MB | 首次导出用框架依赖（要求用户装 .NET 运行时）；NativeAOT 作为后续可选路径 |
