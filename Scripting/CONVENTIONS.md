# ShitEngine C# 代码规范

> 这份文档是**托管侧（C#）的代码规范与命名决策的唯一来源**。
> `Scripting/.editorconfig` 里的机器规则以本文为理由，反过来不成立——
> 工具规则永远解释不了「为什么」。

写作立场：**你自己的 C++ 规范是第一优先级，C# 生态惯例是第二优先级。**
两边冲突时，本文逐条给出结论和理由（而不是「就按 C# 那样吧」）。
与 Unity/Godot 的差异也逐条列明——差异是刻意的，不是疏忽。

---

## 0. 一句话总结

| 维度 | C++ 侧 | 托管侧（本文） | 依据 |
|------|--------|----------------|------|
| 类型/方法/属性命名 | `PascalCase`（`TransformComponent` / `getPosition`） | `PascalCase`（`Transform` / `Position`） | 两边一致 |
| 私有字段 | `m_camelCase`（`m_position`） | `_camelCase`（`_position`） | C# 生态压倒性共识，见 §2 |
| 常量 | `kPascalCase` / `UPPER_SNAKE` | `PascalCase`（`MaxConsecutiveFailures`） | .NET 设计准则 |
| 枚举 | `enum class PascalCase`，项 `PascalCase` | 同左 | 两边一致 |
| 生命周期钩子 | `onStart` / `onUpdate` / `onFixedUpdate` | `OnStart` / `OnUpdate` / `OnFixedUpdate` | **只改大小写，语义不动**，见 §4 |
| 花括号 | Allman（独立成行） | Allman | 两边一致 |
| 缩进 | `Engine/` 用 Tab、`Editor/` 用 4 空格 | 4 空格 | 跟随 C# 生态 |
| 单行 if 花括号 | 不要求（早退守卫写一行） | 同左 | 跟随 C++ 侧实际写法 |
| `this.` / `this->` | 不写 | 不写 | 两边一致 |
| 异常 | 不用（返回值 + 日志） | 内部用，**边界必须捕获** | 见 §6 |

两个「不跟随 Unity」的决定，先放在最前面，因为它们是本文最容易引起争议的地方：

1. **序列化是 opt-in（`[Export]`），不是 Unity 的 opt-out（`[SerializeField]`）。** §3
2. **输入三态叫 `Down`/`Pressed`/`Released`，与 C++ 一致，不是 Unity 的 `Down`/`Key`/`Up`。** §5

---

## 1. 文件与工程组织

```
Scripting/
├── Directory.Build.props              # 编译选项（Nullable、TreatWarningsAsErrors…）
├── .editorconfig                      # 排版与命名规则（机器可执行）
├── CONVENTIONS.md                     # 本文（理由）
├── README.md                          # 怎么构建、怎么跑测试
├── src/ShitEngine.Scripting/          # SDK 程序集（用户脚本编译时引用它）
│   ├── Math/                          # Vector2 / Color / Rect（与 C++ 布局逐字节一致）
│   ├── Reflection/                    # FieldKind / FieldValue / [Export] 扫描
│   ├── Runtime/                       # GameObject / Component / Transform / Scene / 门面
│   ├── Input/                         # KeyCode / MouseButton
│   └── *.cs                           # ScriptBehaviour / [Export] / ScriptHost / Log
└── tests/ShitEngine.Scripting.Tests/  # xunit（对应 C++ 的 Tests/）
```

**目录与命名空间对称**：`Scripting/src/ShitEngine.Scripting/Reflection/FieldKind.cs`
的命名空间是 `ShitEngine.Reflection`。与 C++ 侧 `Engine/include/ShitEngine/Reflection/`
→ `namespace Shit::Reflection` 完全同构。

**一个文件一个公开类型**（`Runtime/Facades.cs` / `Runtime/Backends.cs` 是刻意的例外：
它们是一组强内聚的小接口/门面，拆开反而看不出「四个后端构成一个世界」）。
C++ 侧同样是「一个类一个头文件」，这条是照搬。

**没有 `#region`。** 与 C++ 侧不写 `#pragma region` 一致；一个文件要 region 才读得下去，
说明它该拆了。

---

## 2. 命名

### 2.1 私有字段是 `_camelCase`，不是 `m_camelCase`

这是**唯一**一处刻意偏离你的 C++ 规范的地方，理由是压倒性的：

- .NET 官方设计准则、CoreFX/ASP.NET Core 全部源码、Godot 的 C# 绑定、
  Unity 的官方 C# 模板（不含用户脚本）——**无一例外**用 `_camelCase`。
- `m_` 前缀在 C# 里没有任何主流代码库使用。它会让 IDE 的
  "use parameter" 重构、`dotnet format`、Roslyn 分析器的默认规则全部失效或提示噪音。
- 反过来，`_camelCase` 提供的**信息量与 `m_` 完全相同**（一眼区分私有字段）。

**权衡结论**：跨语言时，命名前缀是成本最低的差异点（读到 `_speed` 就自动知道是私有字段），
而 C# 生态一致性是可量化的收益（分析器、格式化、模板生成）。因此跟随 C# 生态。

`static readonly` 字段同样 `_camelCase`，**不用** `s_` 前缀（`s_` 是 Win32/Google C++ 传统，
C# 里没有共识，你的 C++ 项目也没用）。

### 2.2 其余一律 PascalCase

| 成员 | 命名 | 例 |
|------|------|-----|
| 公开/受保护字段、属性、方法、事件 | `PascalCase` | `Speed` / `IsValid` / `GetComponent<T>()` |
| 私有方法 | `PascalCase` | `CollectMembers()` |
| 局部变量、参数 | `camelCase` | `elementKind` / `scriptType` |
| 常量（`const`） | `PascalCase` | `MaxConsecutiveFailures` |
| 静态只读 | `PascalCase`（公开） | `GameObject.None` |
| 接口 | `I` + `PascalCase` | `IWorldBackend` |
| 类型参数 | `T` / `T` + 描述 | `T` / `TKey` |
| 枚举类型与项 | `PascalCase` | `FieldKind.Vector2` |
| 特性类 | `PascalCase` + `Attribute` | `ExportAttribute`（使用时写 `[Export]`） |

**公开可变字段只允许出现在纯数学值类型里**（`Vector2`/`Color`/`Rect`——而它们实际是
`readonly struct` + 属性）。其余一律用属性。这条由 `CA1051` 在构建期强制。
理由与 C++ 侧「字段私有 + getter/setter」一致，C# 里还有额外好处：
属性可以是表达式体、可以做校验、调试时能断点。

### 2.3 字段名不做任何大小写/前缀变换

`[Export] public float Speed` 在 `.scene` 里的键名就是 `Speed`，不做任何转换。

**为什么**：`FieldInfo::name` 就是序列化键。加一层变换（比如统一转 `camelCase`）
会让「C++ 侧叫 `m_speed`、C# 侧叫 `Speed`」变成两套键，将来任何迁移都要多一份映射表——
而映射表正是 Phase 1.6 花大力气消灭的东西。

---

## 3. 序列化：`[Export]` 是 opt-in

### 3.1 为什么不用 `[SerializeField]`

Unity 的 `[SerializeField]` 语义是**给私有字段破例**：public 字段本来就自动序列化（opt-out）。

托管侧**不能**照抄这个语义，因为 C# 对象里有一堆绝不该进反射表的东西：

| 不该导出的东西 | 来源 |
|----------------|------|
| `<Speed>k__BackingField` | **每个自动属性**都会生成这个编译器字段 |
| `GCHandle` | 宿主侧持有托管对象用的句柄 |
| 缓存字典、`List` 池 | 运行时状态 |
| 委托、事件订阅 | 跨对象引用，序列化后必然悬垂 |
| `Task` / `CancellationTokenSource` | 不可序列化且破坏单线程模型 |

默认全导出的后果是：`.scene` 里出现一堆 `"<Speed>k__BackingField": 200`，
检查器里全是垃圾行。**所以必须是 opt-in。**

Godot 的 `[Export]` 就是 opt-in，本 SDK 与它一致。名字也直接用它——
Unity 用户看到 `[Export]` 一查即懂，且不会误以为「public 字段自动序列化」。

### 3.2 一个特性覆盖整个 `FieldMeta`

不学 Godot 拆成 `ExportRange` / `ExportGroup` / `ExportTooltip` / `ExportEnum`：
GDScript 注解能力有限才需要拆，C# 特性有命名参数。

```csharp
// 最简
[Export] public float Speed { get; set; } = 200.0f;

// 全量（与 C++ 的 SHIT_META 命名参数逐项对应）
[Export(DisplayName = "移动速度", Tooltip = "像素/秒", Min = 0f, Max = 20f, Step = 0.1f,
        Group = "Movement", Unit = "px/s")]
public float MoveSpeed { get; set; }
```

与 `SHIT_META` 的对应表：

| `[Export]` 参数 | C++ `FieldMeta` |
|-----------------|-----------------|
| `DisplayName` | `displayName` |
| `Tooltip` | `tooltip` |
| `Min` / `Max` | `range.min` / `range.max` |
| `Step` | `step` |
| `Group` | `category` |
| `ReadOnly` | `readOnly` |
| `SerializeAlways` | `serializeAlways` |
| `Unit` | `unit` |
| `AssetType` | `assetType` |

### 3.3 字段与属性都支持

```csharp
[Export] public int Lives = 3;                     // 字段：合法（Godot/Unity 用户都这么写）
[Export] public float Speed { get; set; }          // 属性：推荐
```

反射的 `read`/`write` 本来就是委托，C# 属性天然对应 getter/setter。
只支持字段会逼用户写公开可变字段——而那是 C# 里不该存在的写法。

**只读属性**（只有 getter）：`Write` 恒返回 `false`，值不变。这与 C++ 侧
「无 setter 的属性不落盘」同义。

### 3.4 `ReadOnly` 与 `SerializeAlways` 是两个独立轴

```csharp
[Export(ReadOnly = true)]                          // 检查器只读，且**不落盘**
[Export(ReadOnly = true, SerializeAlways = true)]  // 检查器只读，但**仍落盘**
```

`ReadOnly` 的语义是「编辑器是否可编辑」，**不是**「是否序列化」。
需要「只读但必须保存」的载体字段时同时置两个 —— 与 C++ `FieldCodec::ShouldSerialize` 的判定逐条相同。

### 3.5 可编解码的类型

| C# 类型 | `FieldKind` | JSON 形状 |
|---------|-------------|-----------|
| `bool` | `Bool` | `true` |
| `int` / `short` / `sbyte` / `char` | `Int32` | `1` |
| `long` | `Int64` | `1` |
| `uint` / `ushort` / `byte` | `UInt32` | `1` |
| `ulong` | `UInt64` | `1` |
| `float` | `Float` | `1.5` |
| `double` | `Double` | `1.5` |
| `string` | `String` | `"text"` |
| `string` + `AssetType` | `AssetRef` | `"Assets/x.png"` |
| `Vector2` | `Vector2` | `[1.0, 2.0]` |
| `Color` | `Color` | `[255, 128, 0, 255]` |
| `Rect` | `Rect` | `[0, 0, 32, 32]` |
| `enum` | `Enum` | `2`（整数） |
| `ComponentRef<T>` | `ComponentRef` | `123456789`（组件 UUID） |
| `T[]` / `List<T>` | `Container` | `[...]` |

**落到 `Unknown` 的类型一律不导出**（检查器只读展示、不序列化）：
`decimal` / `DateTime` / `object` / `Action` / `Dictionary<,>` / `T?`（可空值类型）。
这与 C++ 侧「不透明类型降级 Unknown」一致——比「尽力猜一个宽度」安全得多。

**直接嵌套容器不支持**（`int[][]` / `List<List<T>>`），与 C++ 的
`vector<vector<T>>` 同样降为 `Unknown`。半支持会静默丢数据。
但「结构体成员是容器」不受限（每个字段自带自己的元素描述符）。

### 3.6 类型级标记：`[ScriptComponent]`

```csharp
[ScriptComponent(DisplayName = "玩家", Category = "Gameplay")]
public sealed class Player : ScriptBehaviour
```

对应 C++ 的 `SHIT_REFLECT(BlackList) + SHIT_REFLECT_BODY(Type)` 组合：
它声明「我是一个可注册的组件类型」。字段可见性由 `[Export]` 单独控制
（C# 侧类型级与成员级标记分了两个特性，C++ 侧一个 `SHIT_REFLECT` 管整类）。

不标记也不会编不过，只是不出现在编辑器的「Add Component」菜单里，
仍可被 `AddComponent<Player>()` 添加——与 Unity `[AddComponentMenu]` 的宽松度一致。

---

## 4. 生命周期钩子：`OnStart` / `OnUpdate` / `OnFixedUpdate`

### 4.1 命名：只改大小写，语义不动

| C++ `Behavior` | 托管侧 `ScriptBehaviour` | Unity 等价物 | Godot 等价物 |
|----------------|--------------------------|--------------|--------------|
| `onCreate()` | `OnCreate()` | —（构造函数） | `_ready()` 之前 |
| `onAttach()` | `OnAttach()` | `OnEnable()` | — |
| `onStart()` | **`OnStart()`** | `Start()` | `_ready()` |
| `onFixedUpdate(float)` | **`OnFixedUpdate(float)`** | `FixedUpdate()` | `_physics_process()` |
| `onUpdate()` | **`OnUpdate()`** | `Update()` | `_process()` |
| `onCollisionEnter(GameObject*)` | **`OnCollisionEnter(GameObject)`** | `OnCollisionEnter2D` | — |
| `onCollisionStay(GameObject*)` | `OnCollisionStay(GameObject)` | `OnCollisionStay2D` | — |
| `onCollisionExit(GameObject*)` | `OnCollisionExit(GameObject)` | `OnCollisionExit2D` | — |
| `onDetach()` | `OnDetach()` | `OnDisable()` | — |
| `onDestroy()` | `OnDestroy()` | `OnDestroy()` | `_exit_tree()` |
| `onAfterDeserialize()` | `OnAfterDeserialize()` | `ISerializationCallbackReceiver` | — |
| `onFieldChanged(name)` | `OnFieldChanged(string)` | — | — |

**为什么不跟 Unity 叫 `Update()`**：你的引擎已经有 `onUpdate` 这个钩子名。
再引进第三个名字（Unity 的 `Update`、Godot 的 `_process`）只会让人反复查文档。
**一个项目内的钩子名必须唯一，跨语言只允许改大小写。** 这条是硬的。

`On` 前缀本身也是两边共有的：C++ 的 `onUpdate`、C# 的 `OnUpdate`。

### 4.2 调用时机与约束（与 C++ 一字不差）

```
onCreate → onAttach → onStart → (固定步)onFixedUpdate / (每帧)onUpdate → onDetach → onDestroy
```

- **`OnFixedUpdate(float fixedDeltaTime)`**：默认 60Hz，与物理同拍，**先于**该步物理模拟。
  参数**恒为常量**（`1/60`）。施力 / 设速一律放这里，放 `OnUpdate` 会让同样的力在高帧率下施加更多次。
- **`OnUpdate()`**：每渲染帧一次。输入、移动、碰撞检测放这里。用 `Time.DeltaTime`。
- **单帧最多 3 个固定步**（防死亡螺旋）。低帧率时超出部分被丢弃 → 慢动作而非穿透。
- **失活对象不驱动**。重新激活后 `OnStart` 仍会补跑（如果从未执行过）。
- **`OnStart` 可能被重复执行**：编辑器进入运行态会 `resetAllBehaviors()`，
  每次点播放 `OnStart` 重新跑一遍（Unity 式「每次运行从头开始」）。
  需要跨运行保留的状态放 `OnCreate` 或 `[Export]` 字段。
- **全局暂停**时 `OnUpdate` / `OnFixedUpdate` 冻结，但 `OnStart` 仍执行。

### 4.3 碰撞回调

由 `PhysicsSystem2D` 在物理步进后派发，**每固定步一次**，只派发给已执行 `OnStart` 的脚本。
回调内可以安全销毁对象 / 移除组件（播放态走延时删除通道）。

---

## 5. 输入：与 C++ 同名，与 Unity 相反

```csharp
Input.IsKeyDown(KeyCode.Space)     // 刚按下（仅一帧）—— Unity 的 GetKeyDown
Input.IsKeyPressed(KeyCode.Space)  // 持续按住          —— Unity 的 GetKey
Input.IsKeyReleased(KeyCode.Space) // 刚松开（仅一帧）—— Unity 的 GetKeyUp
```

**故意不跟 Unity 走。** 脚本作者在 C++ 与 C# 之间来回切，用词一致比迁就 Unity 更重要；
两套语义并存（同名不同义）才是真正的踩坑源。`AGENTS.md` 的输入系统一节也写明了这一点。

**优先用动作映射**：

```csharp
Input.IsActionDown("Jump")   // 键位绑定在项目设置里，玩家可改键
Input.GetAxis("Horizontal")  // -1 / 0 / 1
```

---

## 6. 异常处理：唯一的硬规则

> **托管异常绝不能穿透到引擎。** 跨 P/Invoke 边界抛异常 = 进程崩溃。

这一条不是风格偏好，是进程存活问题（`ARCHITECTURE_ROADMAP.md` 附录「异常穿透」条）。

规则：

1. **所有引擎调用的托管回调入口必须 try/catch**。本 SDK 把它收敛在
   `ScriptDispatcher.Invoke(...)` 一处——脚本钩子只从这里进。
2. **捕获后必须记日志**，不能 `catch { }` 静默。
3. **连续失败 3 次即禁用该脚本**（`ScriptDispatcher.MaxConsecutiveFailures`）。
   没有熔断的话，一个在 `OnUpdate` 里必崩的脚本会在 144 FPS 下每秒写 144 条完整堆栈——
   磁盘几小时就满，真正的第一条错误被淹没。
4. **`async`/`Task` 一律禁止。** 引擎是全同步单线程模型，`ScriptBehaviour` 刻意
   不暴露任何异步 API。`OnUpdate` 里 `await` 会让回调跨线程返回，破坏全部前提。
5. 引擎内部（SDK 自身）**不抛异常做控制流**，用返回值 + 日志表达可恢复错误：
   `GetComponent<T>()` 返回 `null`、`IsValid` 为假、写值返回 `false`。
   只有「调用者写错了代码」才抛（如 `ArgumentNullException`、`Transform` 缺失）。

`Debug.Assert` 的语义与 C++ `ST_ASSERT` 一致：只用于「此处为假则一定是 bug」。
区别是托管侧**不 abort 进程**（脚本崩溃不该带走编辑器），改为记 CRITICAL 后抛
`InvalidOperationException`——炸的是脚本，不是编辑器。

---

## 7. 值类型与布局

`Vector2` / `Color` / `Rect` 是**跨语言二进制契约**，布局必须与 C++ 逐字节一致：

| 类型 | C++ | 布局 | 钉住它的测试 |
|------|-----|------|--------------|
| `Vector2` | `glm::vec2` | 8 字节（2×float） | `Vector2_Layout_MatchesGlmVec2` |
| `Color` | `Shit::Color` | 4 字节（4×uint8） | `Color_Layout_MatchesCppColor` |
| `Rect` | `Shit::Rect` | 16 字节（4×float） | `Rect_Layout_MatchesCppRect` |

`Color` **不是** `glm::vec4`（16 字节浮点）——早期 C++ 代码曾按 16 字节读写这个 4 字节结构，
越界踩内存。托管侧同理：一旦改成 `float` 通道，跨 ABI 传参会把相邻内存读成颜色分量。

`Vector2`/`Color`/`Rect` 都是 `readonly struct`：让它们不可变能消除
「改副本不生效」这类最难查的 bug——脚本里写 `transform.Position.X = 1` 会**编译失败**，
而不是静默无效（Unity 在 `Vector3` 上踩过这个坑）。需要修改时用 `WithX`/`WithAlpha` 或整体赋值。

枚举数值同样是契约（`FieldKind` 共 17 项、`AssetType` 共 8 项、`KeyCode` = SDL3 扫描码）。
`CrossLanguageContractTests` 逐个写死数字并断言——C++ 侧加一项而托管侧忘了改时，它会立刻红。
**这是本项目唯一能拦住「静默串类型」的手段**（串类型没有任何编译错误可依赖）。

---

## 8. 句柄语义：永不悬垂

托管侧对引擎对象的引用一律是**不透明整数句柄**，不是指针。

| 场景 | 行为 |
|------|------|
| 对象被 `Destroy()` | `IsValid` 变假；所有 getter 返回中性值（`""`、`Vector2.Zero`）；**setter 是 no-op，不抛** |
| 组件被移除 | `IsValid` 变假；`ComponentRef<T>.Get()` 返回 `null` |
| `GameObject.None` | 共享实例，`IsValid` 恒假（不是 `null`，可链式调用） |
| `Component.Owner` | 组件失效时返回**同样失效**的 `GameObject`，不返回 `null` |
| `GameObject.Transform` | 对象有效但无 Transform → **抛**（引擎不变量被破坏，早炸比晚炸好） |

设计原则：**能返回中性值就不返回 null**（除非 `null` 本身有信息量，如 `GetComponent<T>()`）。
脚本里「取一个可能不存在的对象」若能直接链式调用，就不必在每个调用点判空。

`Scene.GameObjects` 返回**快照**而不是活视图：C++ 侧「迭代场景容器时直接删除元素」崩过多次
（`AGENTS.md` 有明确警告），托管侧从 API 形状上杜绝这种写法。

---

## 9. 注释与文档

- **公开 API 一律 XML 注释**（`<summary>` + `<remarks>` + `<param>` + `<exception>`）。
  缺注释不阻断构建（`CS1591` 已关），但新代码应写。
- **注释解释「为什么」，不复述「做了什么」。** `// 加一` 没有价值；
  `// 单帧最多 3 步：防死亡螺旋，超出部分丢弃表现为慢动作而非穿透` 才有。
  这条与 C++ 侧完全一致。
- **引用 C++ 对应物**：托管侧的每个概念都该能追到 C++ 侧的实现或文档。
  例：`<remarks>对应 C++ <c>Component::getUuid()</c></remarks>`。
- **不要写「TODO: 以后优化」。** 要么现在做，要么写进 `ARCHITECTURE_ROADMAP.md`。

---

## 10. 提交前自检清单

```powershell
# 1. 编译零警告零错误（TreatWarningsAsErrors 已开，这一步等价于「没有警告」）
dotnet build Scripting/src/ShitEngine.Scripting/ShitEngine.Scripting.csproj

# 2. 全部测试绿
dotnet test Scripting/tests/ShitEngine.Scripting.Tests/ShitEngine.Scripting.Tests.csproj

# 3. C++ 侧回归（托管侧改动不该影响它，但要确认）
ctest --test-dir out/build/x64-debug --output-on-failure
```

自查：

- [ ] 新增的公开成员都有 XML 注释，且注释里说明了「为什么」
- [ ] 新增的 `FieldKind` / `AssetType` / `KeyCode` 项**同步改了** `CrossLanguageContractTests` 的写死数字
- [ ] 新增的值类型有 `Marshal.SizeOf` 布局断言
- [ ] 新增的引擎回调入口走 `ScriptDispatcher.Invoke`（不直接调钩子）
- [ ] 没有 `async` / `Task` / `Thread`
- [ ] 没有 `Console.WriteLine`（一律走 `Debug.LogInfo` 等）
- [ ] 私有字段是 `_camelCase`，公开成员是 `PascalCase`

---

## 附：与 Unity / Godot 的差异表

| # | 项目 | Unity | Godot | ShitEngine | 理由 |
|---|------|-------|-------|------------|------|
| 1 | 序列化标记 | `[SerializeField]`（opt-out） | `[Export]`（opt-in） | **`[Export]`（opt-in）** | C# 对象里有 `k__BackingField`/`GCHandle`/委托，全导出即垃圾 |
| 2 | 每帧钩子 | `Update()` | `_process()` | **`OnUpdate()`** | 已有 C++ `onUpdate`；一个项目内钩子名唯一 |
| 3 | 固定步钩子 | `FixedUpdate()` | `_physics_process()` | **`OnFixedUpdate(float)`** | 同上；且显式传 `fixedDeltaTime` 比读 `Time.fixedDeltaTime` 更不易误用 |
| 4 | 开始钩子 | `Start()` | `_ready()` | **`OnStart()`** | 同上 |
| 5 | 输入三态 | `GetKey`/`GetKeyDown`/`GetKeyUp` | `is_action_pressed` 等 | **`IsKeyPressed`/`IsKeyDown`/`IsKeyReleased`** | 与 C++ `Input` 同名同义 |
| 6 | 变换属性 | `transform`（小写） | `Transform` | **`Transform`** | 公开成员 PascalCase |
| 7 | 组件的类名 == 引擎名 | 是 | 是 | **否，靠 `[NativeComponent]` 声明** | `Camera`↔`CameraComponent` 猜不出来；恰好猜中比猜错更危险 |
| 8 | 脚本宿主 | IL2CPP/Mono | .NET | **CoreCLR + hostfxr（Phase 3）** | `ARCHITECTURE_ROADMAP.md` 决策 D1 |
| 9 | 字段真值位置 | 托管侧 | 托管侧 | **托管侧，`.scene` 是投影** | 同左；ALC 卸载后从快照恢复 |
| 10 | 异常处理 | 抛给引擎 | 抛给引擎 | **边界捕获 + 记日志 + 熔断 3 次** | 跨 P/Invoke 抛异常 = 进程崩溃 |
