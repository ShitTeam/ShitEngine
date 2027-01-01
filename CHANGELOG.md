# Changelog

本项目的所有重要变更都会记录在此文件中。

格式基于 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)，
版本号遵循 [Semantic Versioning](https://semver.org/lang/zh-CN/)。

## [1.5.0] - 2027-01-01

### 新增（编辑器 C# 脚本资产：新建 + 双击打开 IDE）

- **Assets 面板右键「新建 C# 脚本…」**（仅 C# 脚本工程，即 `Scripts/*.csproj` 存在时显示）：弹窗输入类名，经 `Project::createCSharpScript` 校验合法标识符 / 非 C# 关键字 / 全 `Scripts/` 下无同名类（跨子目录查重，避免同名类编译期撞车），按 `Editor/templates/scripts/Script.cs.in` 模板生成到选中的 `Scripts/` 子目录（目录不在 `Scripts/` 内则回落 `Scripts/src/`）。创建后资源面板刷新并选中新文件，状态栏提示按 `Ctrl+B` 构建，构建后该脚本类进入「Add Component」菜单。
- **双击 `.cs` / 右键「打开脚本（IDE）」**：调用项目设置里配置的 `editor.ideExe` 打开该文件（新增 `startIdeFile`，按可执行文件适配参数：`devenv.exe` 用 `/edit`，`code.exe` 用 `--reuse-window`，CLion / Qt Creator 直接传文件）。未配置 IDE 时提示去「项目设置 → 通用 → 代码编辑器」选择。
- 新增模板 `Editor/templates/scripts/Script.cs.in`（`[ScriptComponent]` + `ScriptBehaviour` + `OnStart`/`OnUpdate` 钩子），并加入 `Editor/resources.qrc`。
- 受影响文件：`Editor/assetsdock.{h,cpp}`、`Editor/project.{h,cpp}`、`Editor/idefinder.{h,cpp}`、`Editor/mainwindow.{h,cpp}`、`Editor/resources.qrc`、`Editor/templates/scripts/Script.cs.in`。

### 新增（C# 运行时 API 全覆盖——组件包装 / 层级 / 场景 / Prefab）

- **C ABI 通用反射字段/属性通道**：表末尾追加 `Component_GetFieldJson` / `Component_SetFieldJson` / `Component_GetPropertyJson` / `Component_SetPropertyJson`（值形状复用 `FieldCodec` 与 `.scene` 契约，按反射基类链查找字段/属性，写入后触发 `Component::onFieldChanged` 同步运行时状态），并追加 `Scene_InstantiatePrefab`、`Animator_*`（SetFloat/SetBool/SetTrigger/状态查询与切换）、`Animation_*`（Play/Stop/Pause/Resume/查询）、`Camera_WorldToScreen` / `Camera_ScreenToWorld`。
- **托管 SDK 内建组件包装类**：`Renderer` / `SpriteRenderer` / `Camera` / `AudioSource` / `RigidBody2D` / `BoxCollider2D` / `CircleCollider2D` / `Joint2D` / `Animator` / `AnimationComponent` / `Tilemap` / `UICanvas` / `UITransform` / `UIImage` / `UIText` / `UIButton` / `UITextInput` / `UITextBox` / `UITextArea`，覆盖字段、属性与播放/物理/状态机/相机坐标转换操作。
- **层级 / 场景 / Prefab API**：`GameObject.Parent` / `SetParent` / `Children`（防环由引擎语义保证），`Scene.LoadScene(string)`、`Scene.InstantiatePrefab(string path, string name = "")`，`Component.TypeName`。
- **`IWorldBackend` 扩展**：新增层级、场景切换、Prefab 实例化、字段/属性 JSON、相机/动画/音频/刚体专用操作；`NativeWorldBackend` 全部映射到 C ABI，`FakeWorld` 同步实现并补充 10 条托管侧包装/层级/场景测试（`NativeComponentWrapperTests`，托管测试总数 110→120）。
- `Tests/capi_smoke.c` 为全部新函数补判空断言，并新增真实组件上的字段/属性 JSON 往返断言（含基类继承字段 `m_zIndex` 与 `flipped` 属性）。
- 新增 `Debug.IsDebuggerAttached` / `Debug.Break()` 调试辅助（配合既有 PDB 符号加载，异常堆栈带行号；断点命中仍需外部调试器 `vsdbg` / `netcoredbg`）。
- **托管侧端到端包装探针**：示例脚本新增 `NativeProbe`，在真实宿主 + 真实 `ShitEngine.dll` 里走 `NativeWorldBackend → ShitApiTable → 引擎` 验证字段/属性 JSON、内建组件包装与父子层级（`ShitScriptBridgeE2E` 扩到 64 条检查，含 18 条探针断言）。
- 受影响文件：`Engine/include/ShitEngine/CApi/ShitApi.h`、`Engine/src/ShitEngine/CApi/ShitApi.cpp`、`Scripting/src/ShitEngine.Scripting/Runtime/{Backends,Component,Facades,GameObject,Scene,FieldIo,NativeComponents}.cs`、`Scripting/src/ShitScriptHost.Managed/Native/{NativeAbi,EngineApi,NativeBackends}.cs`、`Scripting/samples/SampleScripts/NativeProbe.cs`、`Scripting/tests/ShitEngine.Scripting.Tests/{FakeWorld,NativeComponentWrapperTests}.cs`、`Tests/capi_smoke.c`、`Tests/scriptbridge_e2e.cpp`。

### 新增（C# 脚本接入编辑器组件工作流）

- **场景树右键恢复「添加组件」子菜单**：与检查器底部 Add Component 共用 `Editor/componentmenu.h`；`Ctrl+B` 构建并注册进 `TypeRegistry` 的 C# 脚本类型与原生组件同列，已持有类型置灰标注「（已有）」；添加走撤销事务 + dirty，添加后自动刷新检查器。
- **`[ScriptComponent(DisplayName=..., Category=...)]` 真正生效**：`TypeInfo` 新增 `displayName` / `category`（`ScriptBridge` 从宿主描述符读取）；检查器组件标题与 Add Component 菜单显示 `DisplayName`（无则裸类名，悬停提示限定名），非空 `Category` 归入分类子菜单。
- **修复无 `[Export]` 字段的 C# 脚本在检查器中完全不可见**：此前 `Inspector::setGameObject` 用 `fields.empty()` 当作「无反射元数据」跳过整个组件，导致只有生命周期钩子的脚本挂载后看不到标题栏/移除按钮；现在只按 `getTypeInfo() == nullptr` 跳过，零字段组件仍显示标题栏并可移除。
- `Script.cs.in` 模板补充一个 `[Export]` 示例字段（`Speed`，含显示名/范围/单位），新建脚本挂载后检查器立即有可编辑字段。
- 受影响文件：`Engine/include/ShitEngine/Reflection/TypeInfo.h`、`Engine/src/ShitEngine/Scripting/ScriptBridge.cpp`、`Editor/componentmenu.h`、`Editor/scenetree.{h,cpp}`、`Editor/inspector.cpp`、`Editor/templates/scripts/Script.cs.in`。

### 修复与发布工程

- **修复跨平台测试不稳定**：`Tests/test_component_uniqueness.cpp` 移除后重加同类型组件的断言此前比较裸指针 `second != first`，Linux/macOS 分配器会复用已释放地址导致 PR CI 失败；改为比较组件 UUID（`second->getUuid() != firstUuid`）。
- **发布工程**：根 `CMakeLists.txt` 与 `Editor/CMakeLists.txt` 版本提升到 `1.5.0`；`build.yml` 的 MinGW Windows job 增加 `setup-dotnet` 以产出带 C# 宿主的 SDK，两个 Windows job 在打包后硬校验 SDK 必含宿主文件与 `lib/dotnet/ShitEngine.Scripting.dll`，`dotnet` job 增加宿主工程跨平台编译；`README.md` 增加 C# 脚本章节与已知限制。

### 变更（设计决策：把「每类型一组件」写成显式硬约束）

> 此前这条约束只藏在容器形状里（`unordered_map<typeId, unique_ptr<Component>>`），没有任何文档声明它是有意为之；想挂同类多实例的人会把它当 bug。**2026-12-26 已拍板：保持约束、明确写下来、加测试钉住。** 决策记录见 `ARCHITECTURE_ROADMAP.md` §5「D6 · 每类型一组件」。

- **约束内容**：同一个 `GameObject` 上，每种组件类型至多一个实例；**原生组件与 C# 脚本一视同仁**——一个脚本类也是一种组件类型，同一对象不能挂两份同类脚本（要两份就建两个对象，或拆成两个脚本类）。六个入口语义一致：`addComponent<T>()` 已持有时不构造第二个、返回已有；`addComponentInstance()` 已持有时**丢弃并销毁传入的重复实例**（不进 `onCreate`/`onAttach`、不覆盖已有字段/UUID）并返回已有；`getComponent<T>()` 没有"第 N 个"；`.scene`/`.prefab` 的同类型重复条目在载入时**合并到已有实例**（后者字段覆盖前者，再保存自愈为单条）；C ABI `GameObject_AddComponent` 幂等；C# `AddComponent<T>()` 返回已有实例；编辑器「Add Component」菜单对已持有类型置灰标「（已有）」。
- **删除从未实现的 C# 多实例开关 `AllowMultiple`**：`ScriptComponentAttribute.AllowMultiple` 自加入起就**没有任何引擎代码读取**（`ScriptBridge` 不解析描述符的 `allowMultiple`，`ShitScriptHostApi.h` 也注明"C++ 侧恒 false"）——写 `AllowMultiple = true` 只会静默无效（第二份被 `addComponentInstance` 丢弃），是比没有开关更糟的假承诺。现从 `ScriptComponentAttribute`、`ScriptTypeDescriptor`、`ExportScanner`、宿主描述符 JSON 与 `ShitScriptHostApi.h` 契约注释中一并移除；引擎本就忽略未知 JSON 键，新旧宿主混用不会失败。C# SDK 用户可见变化：`ScriptComponentAttribute` 只有 `DisplayName` / `Category` 两个属性（`ExportScannerTests.ScriptComponentAttribute_HasNoMultiInstanceSwitch` 钉住）。Host 与 SDK 版本同步发布（同一次构建产物）。
- **修复：C# 脚本类型此前根本不出现在编辑器「Add Component」菜单里**。菜单候选走 `Editor/componentmenu.h` 的 `isComponentDerived`（沿 `TypeInfo::baseType` 链找 `"Component"`），`ComponentRef` 可赋值性检查同理；而 `ScriptBridge::registerManagedTypes` 给脚本 `TypeInfo` 建 builder 时**没挂基类链**（`baseType == nullptr`）→ 脚本类型被菜单静默排除（`preview.cpp` 里"菜单多几个 C# 类型（点上去也真能用）"的注释并未兑现；已真机 E2E 过的只是场景里已写好的脚本）。现每个托管脚本类型 `builder.Base("Behavior")`（`Behavior` 的基类是 `Component`；`ManagedComponent` 自身没有反射 `TypeInfo`）。**只加这一行仍然不生效**：`ScriptBridge` 走 `TypeRegistry::Register(builder.Finish())` 而非 `builder.Register<T>()`，而 `registerType` 此前不解析 `baseTypeName`（只有 `builder.Register<T>()` 或 `ResolveBases()` 才解析）→ `baseType` 依旧为空。修法：`TypeRegistry::registerType` 在注册时就地解析一次 `baseTypeName`（解析不到留待 `ResolveBases()`），所有直接 `Register(TypeInfo&&)` 的调用方一并受益。挂链后菜单列出脚本类，已持有该脚本类型的对象置灰标「（已有）」——与原生组件同一套「每类型一组件」菜单语义。
- **文档**：`GameObject.h` 类注释新增「硬约束：每类型一组件」整段（含六个入口与"若将来反转要动哪些"的指针）；C# SDK 的 `ScriptComponentAttribute` / `GameObject.AddComponent<T>` / `Scene.AddComponent` XML 文档同步；`README.md` 特性列表加入该约束；`AGENTS.md`/`CLAUDE.md`（本地）新增约束 + 托管反射基类链两条规则；`ARCHITECTURE_ROADMAP.md` §5 新增 **D6** 决策记录（理由、落地、反转成本）。
- **测试**：新增 `Tests/test_component_uniqueness.cpp`（8 用例，不依赖 .NET/窗口）——`addComponent<T>` 第二次调用不构造不重跑生命周期不 bump 代数；`addComponentInstance` 丢弃并销毁重复实例（构造/销毁/onCreate/onAttach 计数证明不泄漏、不覆盖已有字段与 UUID）；反射工厂（`SpriteRenderer`）路径同样落到已有实例；**托管脚本**不同类各占槽位可共存、同一类第二份被丢弃、移除后可重挂；`.scene` 同对象重复组件条目合并为一个实例且后条目字段生效、再保存只剩一条；`Prefab::apply` 对已有组件 + 重复条目归并到同一实例；移除后可重新添加（"至多一个"不是"一生一个"）；另 1 条验证不同原生类型互不挤占。既有 `tests/capi_smoke.c`（`GameObject_AddComponent` 重复返回同句柄）与 `ScriptDispatcherTests.GameObject_AddAndRemoveComponent`（C# `AddComponent<T>` 返回同一 UUID）继续看守 C ABI / C# 侧。
- **新自动化冒烟 `Tests/scriptbridge_e2e.cpp`（`ShitScriptBridgeE2E`，把上一轮真机 Editor E2E 的引擎侧链路变成可重复测试）**：此前自动化只到 `scripthost_e2e.c`（直接调宿主函数表，绕开 `ScriptBridge`），Editor 的 5 个 C# 链路缺陷里三个的修法都在 `ScriptBridge` 却只靠手点验证。新测试（`if(TARGET ShitScriptHost)` 下构建；无宿主/程序集/运行时返回 77 SKIP，与 `scripthost_*` 同一约定）在**同一进程、同一份 `ShitEngine.dll`** 里走编辑器/Runtime 的同一入口 `ScriptBridge::Load(exeDir/ShitScriptHost.dll, exeDir/SampleScripts.dll)`，64 条检查：宿主就绪 → 托管类型注册/稳定 typeId → **反射基类链到 Component**（本轮修复的回归；正是它抓出了 `registerType` 不解析 `baseTypeName` 的残余问题）→ 描述符 JSON 不再输出 `allowMultiple` → `.scene` 里的 `SamplePlayer` 反序列化为 `ManagedComponent` 且 `Speed=123` / `Title` / `Health=77` 经挂载前入队 + 实例建成后重放生效 → `SceneManager::Update()` 驱动 `OnStart`（Title→「已开始」），同帧 `NativeProbe` 在真实宿主里验证内建组件包装 / 字段属性 JSON / 层级（18 条断言）→ `FieldInfo` 写 `Speed=456` 读回（写穿到托管实例）→ **同一对象再加一份 `SamplePlayer` 被丢弃返回已有、`SampleSpinner` 另占槽位共存、重复 Spinner 也丢弃** → `ReloadWithSceneBarrier("")` 原地热重载：同 typeId、基类链仍完好、**字段 456 /「热重载前」/ 77 全部保留**、新实例句柄、`isStarted` 复位、再 update 重新 `OnStart` → 先 `SceneManager::Destroy()` 再 `Unload()` 后类型注销。CI 的 Windows job 已装 .NET 10 并构建宿主，ctest 会自动跑它（本机 MinGW Debug 实测 **4/4 通过**，该用例 64/64）。
- 受影响文件：`Engine/include/ShitEngine/GameObject/GameObject.h`、`Engine/src/ShitEngine/Scripting/ScriptBridge.cpp`、`Engine/src/ShitEngine/Reflection/TypeRegistry.cpp`、`Engine/include/ShitEngine/CApi/ShitScriptHostApi.h`、`Scripting/src/ShitEngine.Scripting/{ScriptComponentAttribute.cs,Reflection/ExportScanner.cs,Runtime/GameObject.cs,Runtime/Scene.cs}`、`Scripting/src/ShitScriptHost.Managed/Hosting/ScriptHostCore.cs`、`Scripting/tests/ShitEngine.Scripting.Tests/ExportScannerTests.cs`、`Tests/test_component_uniqueness.cpp`、`Tests/scriptbridge_e2e.cpp`、`Tests/CMakeLists.txt`、`README.md`、`ARCHITECTURE_ROADMAP.md`、`CHANGELOG.md`。

### 修复（Editor C# 链路真机 E2E —— 5 个只有真点编辑器才暴露的缺陷）

> 首次用真实 `Editor.exe`（MSVC Debug + Qt）在全新安装的 SDK 上跑通「打开 C# 项目 → Ctrl+B 构建 → 播放 → 改代码热重载」。单元测试与 CI 全绿的情况下暴露出下面 5 个缺陷——正是此前记录的已知缺口「编辑器 C# 链路无自动化验证」。

- **编辑器里 Ctrl+B 永远构建失败**（`ScriptBuilder::makeDotnetArgs`）：给 `dotnet build` 传的 `-p:ShitScriptingDir=<sdk>/lib/dotnet` 在 .NET SDK 10.0.301 上会被误判成第二个项目路径 → `MSBUILD : error MSB1008: 只能指定一个项目`（属性值以 `/dotnet` 结尾触发；补一个结尾 `/` 即正常）。命令行手动 `dotnet build` 不带该属性所以一直成功，CI 也不走 ScriptBuilder。修法：属性值确保以 `/` 结尾。
- **改了代码之后热重载构建失败（文件被编辑器自己锁住）**：托管宿主用 `AssemblyLoadContext.LoadFromAssemblyPath` 加载脚本程序集，Windows 上会锁住 `bin/<Name>Scripts.dll` 直到 ALC 被 GC 回收（异步、时间不确定）；而 Ctrl+B 是「先 `dotnet build`（要覆盖这个 DLL）→ 再 `Host_Reload`」→ 源码一改就 `MSB3021/MSB3027 文件正由另一进程使用`（源码没变时增量构建跳过复制，看不出问题）。`ScriptTypeRegistry.Rebuild` 改为 `LoadFromStream`（有 `.pdb` 时一并传符号流）：映像读进内存、文件句柄立即关闭，`bin/` 的 DLL 随时可被下一次构建覆盖；依赖解析仍走 `_baseDirectory`。
- **热重载把 `[Export]` 字段值全部打回 C# 默认值**：`ReloadWithSceneBarrier` 只释放 GCHandle 再重建实例——新实例是 C# 初始值（实测 `Speed=123` → `200`）。现在释放旧实例前把 `ShouldSerialize` 的字段值捕获进 `m_pendingWrites`（JSON，复用「实例未就绪写入入队」的现成机制），`rebuildScriptAfterReload → ensureScriptInstance` 在 `OnStart` 之前自动重放。字段按名匹配：改名/删除的字段打 WARN 跳过，不影响其余字段。
- **Editor 从 SDK 的 bin 加载宿主时 API 全部静默失效（两个 `ShitEngine.dll` 模块）**：托管宿主用 `[DllImport("ShitEngine.dll")]` 调 `Shit_GetApi`，DllImport 按宿主程序集目录解析原生 DLL。开发树 `out/build/<配置>/bin/Editor.exe` + 项目 `sdkDir` 指向另一次安装（或不同版本的 SDK）时，宿主从 SDK 的 bin 加载 → 进程里同时存在**两个** `ShitEngine.dll`：托管侧拿到另一个模块的 API 表（那个模块的 `EngineContext` / 日志器从未初始化）→ `Bootstrap` 仍成功、类型照常注册，但 `Input` 恒 0、`Time.DeltaTime` 恒 0、`Scene.Find` 永远无效、`Debug.Log*` 静默消失（全是 `fn?.Invoke(...) ?? default` 的静默回退）。实测 `Get-Process` 模块列表可看到两份 `ShitEngine.dll`。修法：`EnginePreview::loadProjectManagedScripts` **优先取 Editor.exe 同目录的 `ShitScriptHost.dll`**（= 同一份 `ShitEngine.dll`），exe 目录没有才回退项目 SDK 的 bin/。
- **C# 项目一打开就刷一条 ERROR**：`PluginManager::LoadFromConfig` 对没有 `plugins` 数组的 config 打 `[PluginManager] Config missing 'plugins' array`——而 C# 项目按设计不写 `plugins`（写的是 `scriptAssembly`）。改为对带 `scriptAssembly` 的 config 记 INFO「C# 项目（scriptAssembly）：无 C++ 插件，跳过 plugins」。Editor 与导出的 C# 游戏启动都受益。
- **真机验证**（MSVC Debug + Qt；SDK `cmake --install` 到 `out/build/_editor_test/sdk`，Qt 运行时用 windeployqt 部署；C# 测试项目 `CsEditorTest` 由 C# 模板生成，场景 Hero 挂 `Player` 脚本，`Speed=123`）：
  - 打开项目：`[Preview] 项目托管脚本已接入：宿主 .../msvc-qt/bin/ShitScriptHost.dll，程序集 .../CsEditorTestScripts.dll`；`OnStart` 的 `Debug.LogInfo` 经 `[App]` logger 进日志文件（`PROBE-LOG: OnStart speed=123`）。
  - Ctrl+B：`热重载：已捕获 2 个托管字段值，重建实例后恢复` → 重建 → 新程序集生效（`PROBE-LOG-V2`）且 `Speed` 仍为 123。
  - 播放：`OnUpdate` 跑了 30 帧（`dt=0.045`）；`OnFixedUpdate` 的重力积分使 `pos.y` 240 → -686.37（`Position` setter 经引擎 API 生效）；`Scene.Find("Hero")` 有效、`world=preview_…`。
- 受影响文件：`Editor/scriptbuilder.cpp`、`Editor/preview.cpp`、`Engine/src/ShitEngine/Plugin/PluginManager.cpp`、`Engine/src/ShitEngine/Scripting/ScriptBridge.cpp`、`Scripting/src/ShitScriptHost.Managed/Hosting/ScriptTypeRegistry.cs`；`AGENTS.md` / `CLAUDE.md` 同步。

### 修复（系统注册显式化 —— PhysicsSystem2D 进默认系统 + 组件注册收口到基类）

- **`PhysicsSystem2D` 改为 `Scene::init()` 的默认系统（第四个内建系统）**：此前它是「第一个 `RigidBody2D` 挂载时自愈 `registerSystem<PhysicsSystem2D>()`」——场景的系统列表取决于内容与反序列化顺序；编辑器「场景系统」页枚举 `getRegisteredSystemTypeNames()`，在挂刚体之前根本看不到 `PhysicsSystem2D`，重力/像素比例等反射字段没有入口可改。现在 `Scene::init()` 固定注册 **Behavior(0) / Physics(50) / Render(100) / UI(200)**：空场景也有物理世界（一次 `b2CreateWorld` 的开销），字段始终可编辑。**去掉 `RigidBody2D` / `Joint2D` 的 `onAttach` 自愈 `registerSystem`**；「数据尚未就绪」类自愈（`ensureSimulationState()` 补建刚体/关节、物理 API 前的 `ensureBody()`）保留。
- **序列化适配（否则默认系统会吞掉物理设置）**：`kDefaultSystemNames` 增加 `PhysicsSystem2D`；落盘规则改为「默认系统且有反射字段 → 写；默认系统且无字段 → 不写；非默认系统 → 照旧全部写」——新存的 `.scene` 会带一条 `PhysicsSystem2D` 的 `m_gravity` / `m_pixelsPerMeter`，没有反射字段的 Behavior/Render/UI 仍不写。载入时**文件里列出的默认系统字段必须恢复**（旧代码 `kDefaultSystemNames.count(name) → continue` 会在 Physics 变成默认系统后把这些字段静默丢掉）；旧文件（无 `systems` 或没列 Physics）载入后保留默认物理设置。
- **`Component::onAttach()` / `onDetach()` 成为唯一注册/注销入口**：`m_isRegistered = scene->registerComponent(this)`、`unregisterComponent(this)` 收口进基类；删除 6 个组件族（`Behavior` / `CameraComponent` / `RendererComponent` / `UIRendererComponent` / `RigidBody2D` / `Joint2D`）各抄一遍的样板，以及 `Behavior` / `Animator` / `AnimationComponent` 等「只调基类」的空覆写。`m_isRegistered` 语义明确为「被某个 System 的 `onComponentAttached` 认领」——没有系统处理的组件（如 `TransformComponent`）保持 `false`，之后注册新系统时 `System::init` 的补扫仍可再次认领（基类 `onAttach` 重新广播）。附带修正：碰撞体（Box/Circle）过去 `onDetach` 从不调 `unregisterComponent`，`PhysicsSystem2D::onComponentDetached` 里「碰撞体卸下清接触对」的分支是死代码——现在统一注销会走到它（清掉该刚体的活动接触对，下一固定步接触重建会重新 Enter）。
- **`~Scene()` 调用 `destroy()`（幂等）**：`~Scene() = default` 时若调用方没显式 `destroy()`（解析失败丢弃半构建场景、单测局部对象…），组件 `onDestroy` 不跑、系统不销毁 → `b2World` 泄漏。Physics 成为默认系统后**每个** Scene 都持有一个世界，而 Box2D 是固定的 **128 个 world 槽位**数组——测试进程里几十个场景就会耗尽（`b2CreateWorld` 返回 `{0}`）。同时 `PhysicsSystem2D::~PhysicsSystem2D()` 调 `destroy()` 兜底；`init()` 对无效 world id 报 ERROR 而不是假装初始化成功。
- **测试**：`test_scene.cpp` +3（默认含物理系统且空场景可 `update` / 未 init 场景不再隐式注册物理、晚注册经基类 `onAttach` 补挂 / `m_isRegistered` = 被系统认领）、`test_serialization.cpp` +2（物理字段往返 / 旧文件保留默认值）；既有系统测试补 `PhysicsSystem2D` 与优先级断言。159 → **164 用例，1704 → 1748 断言**（MinGW Debug 全绿，`ctest` 3/3）。
- 文档：`AGENTS.md` / `CLAUDE.md` 的「物理系统自愈注册」段落改为「物理系统是默认系统」+ `~Scene` 说明 + 组件注册收口；`README.md` 同步；`PhysicsSystem2D.h` / `inspector.cpp` 等注释更新。

### 修复（对象模型不变量 —— 运行态新建对象「半在场」）

- **运行态 `createGameObject` 新建的对象整整一帧 `m_scene == nullptr`**：旧实现把新对象放进 `m_pendingAdditions`，直到 `Scene::update` 末尾的 `processPendingAdditions` 才 `setScene`。后果：①`getScene()` 当帧返回 `nullptr`；②`setParent(已有父对象)` 被跨场景检查拒绝（父对象 `m_scene == scene`，新对象 `m_scene == nullptr`，不等 → WARN 后直接 return，**父子关系丢失**；同一帧新建的两个对象互相 `setParent` 反而成功，行为取决于父对象是否更早创建）；③`addComponent<Behavior>()` 因 `m_scene == nullptr` 跳过 `onAttach`，BehaviorSystem 当帧看不到它；④`containsGameObject` / `getGameObjects()` 查不到它。多个查询（`collectGameObjects`、`findGameObjectByName`、`hasEnabledCamera`、CApi 句柄解析）不得不各自打补丁覆盖 pending——「对象是否在场景里」没有单一答案。
- **修复**：删除 `m_pendingAdditions` 与 `processPendingAdditions`——**创建即属于场景**（运行态与编辑态同一条路径：先入 `m_gameObjects` → 立即 `setScene` → `bumpGeneration`），只有**销毁**区分运行态（延迟到帧末）与编辑态（立即）。`Scene::addGameObject` / `createGameObject` 先存裸指针再 `setScene`：`onAttach` 回调内可能再创建对象（`vector` 重分配），不能再用 `m_gameObjects.back()` 摸容器。
- **测试**：`Tests/test_scene.cpp` 新增 4 个运行态用例（`Game::SetIsRunning(true)` + RAII guard 复位）——此前全仓库**没有任何测试覆盖运行态分支**（`SetIsRunning` 在 `Tests/` 零命中）：创建即入容器/getScene/contains/find；运行态新建对象当帧可挂到已有父对象下（含先建子后建父的顺序）；`addComponent<Behavior>` 立即 `onAttach` 并被认领、同帧 `update` 触发 `onStart`；运行态删除仍延迟到帧末。用例总数 155 → **159，断言 1687 → 1704**（MinGW Debug 全绿；ctest 3/3）。
- 文档：`AGENTS.md` / `CLAUDE.md` 增补「对象在场的不变量」；相关注释同步（`ShitApi.h` / `ShitApi.cpp` / `ShitApiHandles.*` / `SceneSerializer.cpp` / `Editor/preview.cpp` / C# SDK 的 `Scene.CreateGameObject` 与 `Backends.cs` XML 文档）。

### 修复（Phase 3 收尾 —— 6 个"整条链路跑不通"的缺陷）

> 这些缺陷有一个共同特征：**单元测试全绿，但真实的编辑器 / 导出游戏里链路是断的**。
> 原因是 `scripthost_e2e.c` 走纯 C 路径、绕开了 Editor 与 Runtime，于是"宿主本身能用"
> 被误当成"C# 集成能用"。以下每一条都是在真机装配导出包并运行 `ShitRuntime.exe` 时
> 暴露出来的，不是代码审查发现的。

- **编辑器从未加载过 C# 脚本宿主**：`EnginePreview::loadManagedScripts()` / `reloadManagedScripts()` 在整个仓库里**零调用点**（grep 只命中定义与声明）。于是编辑器打开 C# 项目时 `ScriptBridge` 从未被调用、托管类型从未注册进 `TypeRegistry`、场景里的托管组件根本不存在 —— **C# 脚本在编辑器里完全不运行**。新增 `EnginePreview::loadProjectManagedScripts(const Project&)`，在 `enterProject` 的场景加载**之前**调用（顺序硬约束：`.scene` 里的托管组件按类型名反查 `TypeRegistry`，宿主没加载时那个名字不存在，反序列化会把组件整块丢掉且不报错）；失败时日志红字 + 状态栏双写，不再静默。`onBuildFinished` 增加 C# 分流：走 `reloadManagedScripts`（保留场景对象）而不是 C++ 插件的 `reloadProjectPlugins`（销毁场景对象 —— 对托管是错的，`ManagedComponent` 是引擎 DLL 里的真 C++ 对象，销毁就丢位置与已改字段）。
- **`Runtime` 从不加载 C# 宿主 —— 导出的游戏里脚本完全不跑**：`Runtime/src/main.cpp` 只有 `PluginManager`（C++ 插件）路径，而 C# 项目的 `config.json` 写的是 `scriptAssembly`、**刻意不写 `plugins`**。于是导出包双击后场景里的托管组件全部"查不到类型"。现在在插件加载之后、`LoadSceneFromFile` **之前**按 `scriptAssembly` 加载宿主；缺失或加载失败是**硬失败**（`return 1` 并打出修法），因为写了 `scriptAssembly` 就说明这个游戏靠脚本跑，静默降级会得到"游戏启动了、画面在、但什么都不发生"。清理顺序同步修正：`ScriptBridge::Unload()` 必须在 `Game::Destroy()` **之后**（场景里的 `ManagedComponent` 持有 `GCHandle`，先卸宿主 = UAF）。`ShitEngine.h` 统一入口新增 `ScriptBridge.h`（它不 include 任何托管头、不链接 hostfxr，不会给没有 .NET 的机器增加编译期依赖）。
- **托管字段的 `.scene` 往返静默丢值**（最隐蔽的一条）：`Prefab::applyInternal` 的顺序是「工厂建组件 → 写字段 → 挂载」，而托管实例只在**挂载后**才创建，于是字段写入那一刻 `m_script == 0`，写访问器返回 false、值被丢弃、每个字段刷一条 `[Prefab] 字段 X 无法从 JSON 恢复`。症状是「保存场景时字段是对的，重开就变回 C# 默认值」，而日志把方向指向"序列化格式坏了"——实际是时序问题（原生组件无此矛盾：字段就在 C++ 对象内存里）。新增 `ManagedComponent::queuePendingFieldWrite()` + `m_pendingWrites`：实例未就绪时写入**入队并返回 true**（值确实被接收了，只是延后落盘；返回 false 会打误导性 WARN），`ensureScriptInstance()` 建成实例后**在返回前**按原顺序重放（必须早于 `OnStart`，否则用户代码读到默认值）。真机验证：场景写 `Observed=7777 / ObservedText="最终验证"`，探针脚本 `OnStart` 观察到完全一致的值。
- **C# 项目导出永远失败**：`collectDotnetPayload()` 用 `project.pluginDllPath()` 找托管程序集，而该方法读 `config.json` 的 `plugins` 数组（C# 项目不写它），于是恒返回空串、报「C# 脚本程序集未构建」—— 把「路径解析错了」伪装成「你没构建」。新增 `Project::scriptAssemblyPath()` 作为**唯一**的脚本产物路径入口（按磁盘实际内容分派：`.csproj` 存在 → `bin/<Name>Scripts.dll`，否则 `pluginDllPath()`），导出器与编辑器预览共用它。失败信息按「配置问题 / 构建问题」分开报。
- **SDK 安装缺托管 SDK 程序集**：`Engine/CMakeLists.txt` 没有任何 install 规则把 `ShitEngine.Scripting.dll` 装到 `<sdk>/lib/dotnet/`，而项目模板与导出器都按那个约定查找 —— **新建的 C# 项目 `HintPath` 指向不存在的路径，`dotnet build` 直接失败**。新增动态 GLOB 的 install(CODE)（找不到时 STATUS 提示而不 configure 失败 —— 引擎必须能在没有 .NET 的机器上安装与编译）。
- **导出包缺宿主运行所需的文件**（真机 `LoadLibrary` 报 126 / 「找不到 runtimeconfig」）：导出器只拷了 `ShitScriptHost.dll`，漏了宿主 boot 必需的三个文件（`ShitScriptHost.Managed.dll` / `.runtimeconfig.json` / `.deps.json`）与它的直接依赖 `nethost.dll`。原生 shim 按**自己所在目录**硬编码查找这几个文件，没有任何搜索策略会去别处找。现在逐个校验且**缺任何一个都是硬失败** —— 产出"双击后进程立刻退出"的包比导出时报错糟得多，而 126 既不说是哪个依赖缺失、也不区分"文件不存在"与"依赖不存在"。

### 修复（编辑器 / 构建）

- **`preview.h` 的文档注释被 `*/` 提前闭合**：注释里写了 `out/build/*/bin/`，其中的 `*/` 结束块注释，后续文档文本变成注释外代码，MSVC 报一串 `C2143 / C2018 / C3872` 并连带 `preview.cpp` 一片 `C2065`。改为 `out/build/<配置>/bin/`。
- **`ScriptBuilder` 的 C# 构建前缺少 SDK 检查**：托管 SDK 目录为空时给出可读提示，而不是让 `dotnet build` 抛一条 HintPath 找不到的原始错误。

### 测试

- 新增 `Tests/test_managed_scene_roundtrip.cpp`（4 用例 / 23 断言）—— 守护「实例未就绪时字段写入进队列而不是丢失」这条修复。**刻意不依赖 .NET**：要测的是队列语义（写访问器在实例缺失时做了什么），不是 CLR 本身，而 CI 四平台里三个没有 .NET。用例总数 151 → **155 用例 / 1687 断言**，MinGW Debug 与 MSVC Debug 双工具链全绿。
- 真机端到端：装配完整导出包（SDK bin + 托管宿主四件套 + nethost + 脚本程序集 + 自包含 .NET）并运行 `ShitRuntime.exe`，验证「3 个脚本类型注册 → 场景加载 → 托管组件字段从 `.scene` 恢复 → `OnStart` 观察到正确值」全链路。

### 新增

- **C# 脚本宿主 `ShitScriptHost.dll`（阶段 3.1/3.2/3.5）—— C# 集成正式打通**：新增**两张 C 表**的完整实现。`ShitApi.h`（Phase 2，引擎→调用方）之外新增 `Engine/include/ShitEngine/CApi/ShitScriptHostApi.h`（调用方→引擎的反向表），两者合起来才是完整跨语言契约。落地形态是「原生 shim + 托管程序集」两层：
  - **`Scripting/src/ShitScriptHost.Native/`（原生 C++ DLL，导出 `Shit_CreateScriptHostApi`）**：职责薄到可以一眼看完——用 nethost 找 hostfxr、boot CoreCLR、加载托管程序集、取 `[UnmanagedCallersOnly]` 的 `Bootstrap` 函数指针并转发一次。**它不含任何宿主逻辑**，因为它是唯一「错了整个进程起不来」的地方（CLR boot 失败/路径不对/版本不匹配），而那种错误最难调试（没有托管栈可看）。用 nethost 而不是手写 `LoadLibrary("hostfxr.dll")`：后者要自己处理「找 dotnet 根 / 挑 hostfxr 版本 / 读 runtimeconfig / 组装 argc-argv」，得到一个「在我机器上能跑」的版本，用户换 .NET 版本就崩。
  - **`Scripting/src/ShitScriptHost.Managed/`（托管宿主）**：实现 `ShitScriptHostApi` 全部 13 个函数。四个后端（`NativeWorldBackend` / `NativeTimeSource` / `NativeInputSource` / `NativeLogSink`）把 `ShitApiTable` 的 85 个函数指针转成强类型委托 —— **转换集中在一处**（`EngineApi.Create`），因为签名写错在 x64 上往往不会崩（多余参数被忽略、返回值寄存器对得上就"看着正常"），症状是"某个字段偶尔读到垃圾"。`ScriptTypeRegistry` 扫描脚本程序集产出描述符；`ScriptInstanceTable` 管实例（**句柄单调递增、永不复用**，与 `ShitGameObject` 同一条纪律）；`FieldJson` 实现 `FieldValue` ↔ JSON，**逐 kind 与 `Shit::FieldCodec` 同形**。
  - **为什么字段值走 JSON 而不是再设计一个跨语言 `ShitValue` 联合体**：`.scene` 本来就是 JSON，`FieldCodec` 已把「FieldValue ↔ JSON」每种 kind 写过一遍并被测试钉住。再造跨语言变体类型等于把那张验证过的映射表手抄第二遍 —— 而"两份实现慢慢漂移"正是 Phase 1 花整轮删掉的东西（`AUDIT.md` S3/S7/S8）。代价是编解码开销，但它**不在每帧热路径上**（钩子是纯函数调用，只有检查器回读与场景存盘走 JSON）。
- **`Component::getTypeInfo()`：类型身份的唯一入口（阶段 3.2 的关键重构）**：新增虚函数 `Component::getTypeInfo()` + 自由函数 `ComponentTypeIdOf()`，并把**引擎 4 处 + 编辑器 5 处**的 `TypeRegistry::Get(typeid(*comp))` 全部改走它。原因：`ManagedComponent` 是**一个 C++ 类服务 N 个托管脚本类型**，若身份仍由 RTTI 决定，则①所有脚本拿到同一个 typeId → `GameObject` 的组件容器是 `map`，同对象挂两个脚本时**后者静默覆盖前者**；②`.scene` 里托管组件的 `type` 会写成 `"ManagedComponent"` → 重开场景脚本全变基类、`[Export]` 字段全丢；③检查器按 `ManagedComponent` 的字段集渲染而非脚本自己的。默认实现返回 `TypeRegistry::Get(typeid(*this))`（对原生派生类自动正确），`ManagedComponent` 覆写它返回脚本自己的 `TypeInfo` —— **下游完全看不出差别**，与 `FieldInfo::read/write` 消掉"原生/托管"差异是同一手法。
- **`ManagedComponent`（`Engine/include/ShitEngine/Scripting/ManagedComponent.h`）**：托管脚本在 C++ 侧的**代理**（`Behavior` 子类），持 `ShitScriptInstance` 句柄。所有权/生命周期/虚派发全部沿用现有机制——`GameObject` 用 `unique_ptr<Component>` 持有、`BehaviorSystem` 只认 `Behavior*`，所以代理必须是真 C++ 对象。这不是妥协：Unity 的 IL2CPP 也是同一思路。`onDestroy` 里立即 `Host_DestroyInstance` 释放 `GCHandle`（**不等析构**：两者之间可能隔着很长一段，期间 C# 对象仍被强引用却已失效，脚本会看到"活着但无效"的怪状态）。
- **`ScriptBridge`（`Engine/include/ShitEngine/Scripting/ScriptBridge.h`）**：引擎里**唯一**知道 `ShitScriptHost.dll` 存在的地方。加载宿主、取函数表、把托管描述符翻译成 `TypeInfo` 注册进 `TypeRegistry`（含 factory 与字段访问器）、热重载编排。引擎其余部分（`BehaviorSystem`/`Prefab`/`SceneSerializer`/`Inspector`）**完全不知道托管的存在**。
  - **为什么不复用 `PluginManager`**（`ARCHITECTURE_ROADMAP.md` §4 原本的设想）：C++ 插件是「DLL 里 `RegisterPluginTypes()` 在引擎进程内直接调 `TypeRegistry::Register`」；托管宿主是「类型在 CLR 里，factory 必须回调 `Host_CreateInstance`，且类型本来就不在引擎的 TypeRegistry 里——需要先问宿主有哪些类型再翻译」。强行合并会让 `PluginManager` 里出现「如果这个插件是托管的就…」的分支，而那个分支要做的事与插件加载毫无关系。分开后 `PluginManager` 一行不改。
  - **引擎在完全没有 .NET 的机器上也能编译和运行**：本层不 include 任何托管头、不链接 hostfxr。宿主 DLL 是运行时按路径尝试加载的，找不到就 `IsAvailable()` 为假，其余一切照常（纯 C++ 项目、CI 四平台、headless 测试都不受影响）。
- **热重载（阶段 3.5）`ScriptBridge::ReloadWithSceneBarrier()`**：引擎内唯一正确的三步编排 —— ①遍历场景对每个 `ManagedComponent` 调 `releaseScriptForReload()`（释放 GCHandle）；②卸载/重载程序集并重建类型表；③重建实例。顺序写反即 UAF（旧程序集已卸载、组件还持有它的 GCHandle）。**与 C++ 插件热重载刻意不同**：那边屏障是"销毁场景对象"（vtable 在 DLL 里），这边**保留对象**——`ManagedComponent` 是引擎 DLL 里的真 C++ 对象，销毁它等于丢掉场景数据（位置、已改字段），而那正是 3.5 验收要求不能发生的事。编辑器侧 `EnginePreview::reloadManagedScripts()` 是唯一调用者。
- **可卸载程序集加载（`ScriptLoadContext`）**：`collectible: true` 的 `AssemblyLoadContext`，`ShitEngine.Scripting` 走**共享**分支（复用进程内那一份）。这一步是热重载的地基，也是本项目踩得最深的一个坑：早先用 `Assembly.LoadFrom(path)` 按路径加载，结果加载了**第二份** `ShitEngine.Scripting` 副本 → 脚本里的 `SamplePlayer : ScriptBehaviour` 基类来自新副本、宿主的 `typeof(ScriptBehaviour)` 来自第一份 → `IsAssignableFrom` 返回 **false** → **所有脚本类型都扫不出来**，且没有任何报错。现在优先从 `AppDomain.CurrentDomain.GetAssemblies()` 复用，只有进程里真没有才按路径加载。
- **C# 脚本工程支持（阶段 3.4）**：
  - `Project::ScriptLanguage`（`Cpp` / `CSharp`）+ config.json 的 `scriptLanguage` 字段。**老项目没有该字段时按磁盘现状推断为 C++**，行为一字不改；新建项目显式落盘。脚本语言**只在创建时可选**（项目设置页只显示不给改）：C++ 是 CMake + 插件 DLL、C# 是 .csproj + 程序集，中途"切换语言"要么自动迁移（把 .cpp 翻译成 .cs？不可能）、要么丢弃现有脚本。提供一个会丢代码的开关不如诚实地不给。
  - 新增模板 `Editor/templates/scripts/ShitScripts.csproj.in`（`net10.0` + `TreatWarningsAsErrors` + 按路径引用托管 SDK 的 `<Reference>`，**不是 NuGet 包**——本项目不发包，而 `<ProjectReference>` 会要求用户机器上有引擎源码树）与 `Player.cs.in`（开箱可跑的起始脚本，让「新建项目 → Ctrl+B → 挂组件 → 点播放」这条链不需用户先猜怎么写第一个类）。
  - `ScriptBuilder::buildCSharp()` + `Toolchain::Dotnet`：`dotnet build -c Release` **单步**，刻意不复用 CMake 的"configure → build"两段状态机——伪造一个空 configure 步会让日志出现"配置完成"而实际什么都没配，那正是调构建问题时最误导人的东西。
  - `Project::hasScripts()` 改为识别两种工程；`assetsdock` 的 `.cs` 手绘图标（靛紫 `C#` 字标，刻意与 sprite 的蓝紫区分）并把 `cs` 纳入资源面板过滤——脚本是最常改的东西，不该在面板里完全不可见。
- **导出 C# 游戏（阶段 3.6，`gameexporter.cpp`）**：`isManagedProject` 判定后走独立分支 —— 装配脚本程序集 + 全部依赖 + `.runtimeconfig.json`/`.deps.json`（**整目录收**：hostfxr 靠 deps.json 解析依赖、靠 runtimeconfig 决定框架版本，少一个宿主就起不来，而症状是"双击后进程立刻退出"且无任何提示）+ `ShitScriptHost.dll` + **自包含 .NET 运行时**（`hostfxr`/`hostpolicy` + `Microsoft.NETCore.App` 全目录，约 +60MB，换来零前提的绿色包）。`config.json` 里 C# 项目写 `scriptAssembly` 而**不写 `plugins`**——后者是 C++ 插件的加载列表，塞进去会让 `PluginManager` 报"缺导出函数"。SDK 缺 `ShitScriptHost.dll` 时**明确失败**并给修法，而不是产出"双击什么都没发生"的假成功包。
- **端到端验证（`Tests/scripthost_e2e.c`，53 项断言，C 编译器编译）**：这是整个 C# 集成里**唯一能证明链路真的通**的测试 —— 在真实 CLR 里跑一遍「加载宿主 → boot CLR → `Host_Reload(SampleScripts.dll)` → 类型枚举 → 描述符 JSON 形状 → 创建实例 → 派发 `OnStart`/`OnUpdate`/`OnFixedUpdate`（含 fixedDt 传参）→ 逐种 `FieldKind` 的 JSON 往返 → 销毁」。用 C 而不是 C# 写：它验证的是**跨语言边界**，用 C# 写会绕开边界（那只能证明"托管逻辑对"，证明不了"原生能调到它"）。
  - `Tests/scripthost_smoke.c` 单独验证「CLR 能不能起来」这一层（依赖 .NET 安装、runtimeconfig 内容、nethost 路径）。两个测试分开是因为失败时能一眼区分是哪一层。
  - 两者都允许 **ctest SKIP（返回码 77）**：没有 .NET 的机器上宿主起不来是**设计好的降级路径**，不是缺陷。把它们判红只会训练人忽略红色。
- **`Scripting/samples/SampleScripts/`**：端到端测试的输入程序集。它的字段集合**本身就是测试用例** —— 每个成员代表一种 `FieldKind`（float/int/bool/string/AssetRef/Vector2/enum/container/ReadOnly+SerializeAlways），少一种就少一条覆盖，而形状不一致的症状是静默丢数据。另含 `SampleSpinner` 验证「同一对象上能挂两个不同脚本类型」（即 `getTypeInfo()` 存在的理由）。
- **`Tests/test_managed_identity.cpp`（5 用例）**：守护「一个 C++ 类服务 N 个托管类型」这条唯一新增的架构前提 —— 不同脚本类型必须拿到不同 typeId、托管类型必须**没有** C++ RTTI 身份（按 `type_index` 查必须落空）、原生组件的 `getTypeInfo()` 必须与 RTTI 查表一致（保护重构没改变原生行为）、`m_typeId` 未写入时 `ComponentTypeIdOf` 仍给非零 ID、类型名解析用于跨语言 `GetComponent`。**刻意不依赖 .NET**：CI 四平台里三个没有 .NET，而这条身份不变量正是最该在没有 .NET 的环境里被钉住的部分（它一旦破了，只有装 .NET 的人才看得见症状）。
- **稳定 C ABI（引擎，Phase 2.1–2.4）—— C# 基石③落地**：新增 `Engine/include/ShitEngine/CApi/ShitApi.h`，这是引擎对「非 C++ 调用方」暴露的**唯一**接口面，也是将来 `ShitScriptHost.dll`（Phase 3.1）P/Invoke 的**全部内容**。头文件是**纯 C11**（零 C++ 头、零 `namespace`、零 `std::`），由 `Tests/capi_smoke.c` 用**C 编译器**（`-std=c11` / MSVC 的 `/TC /std:c11`）编译并链接进测试可执行来强制保证——`ShitApi.h` 里混进任何 C++ 语法，那个编译单元立刻编不过（已做负向验证：注入一行 `namespace X {}` 后 GCC 报 `unknown type name 'namespace'`）。架构要点：
  - **函数表而非一堆裸导出符号**：`ShitApiTable` 是单个静态结构体，`structSize` + `abiVersion` 是**前两个成员**，调用方先看这两个值决定能安全触碰多少字段，于是「旧调用方 + 新引擎」「新调用方 + 旧引擎」两个方向都活着。约定是**只追加、不改布局**——删一个成员会让所有已编译调用方按错误偏移读函数指针。整个 DLL 只多两个导出符号（`Shit_GetApi` / `Shit_InitReflectionTypes`），不随函数数量膨胀；表内的函数**不必是导出符号**，因此可以随便改名/加参数/被内联，ABI 稳定性只取决于结构体布局。
  - **句柄是不透明 64 位整数，且永不复用**：`ShitGameObject` 载体是新增的 `GameObject::getUuid()`（单调分配原子计数器 + 1 起，`GenerateGameObjectUuid()`），`ShitComponent` 复用既有的 `Component::getUuid()`（随 `.scene` 落盘的持久 ID）。**刻意不用指针值当句柄**——分配器会复用刚释放的地址，一个已销毁对象的旧句柄会在新对象占用同一地址后**静默**指向新对象，没有任何报错。这是「静默串身份」的典型形态，本项目在 `typeId` / 组件 UUID 上已用同一原则堵过一次。
  - **句柄 → 指针是「现查」而非「查表」**（`Engine/src/ShitEngine/CApi/ShitApiHandles.*`）：反向表必须在对象销毁的**每一处**被同步擦除（本项目有 5 条销毁路径：`Scene::update` 延迟清理、`removeGameObject` 两条、`Scene::destroy`、`processPendingAdditions` 墓碑、`GameObject::clean`），漏一处就是可解引用的悬垂指针。现查没有需要维护的状态，于是不存在「漏清理」这种 bug；代价是每次调用一次线性扫描，而对象数在千级、调用只发生在跨边界处，可接受。解析**覆盖延迟添加队列**（新增 `Scene::collectGameObjects()`），否则运行态新建的对象在整整一帧里会被误判为已销毁，脚本里 `CreateGameObject(...)` 后立刻 `SetPosition` 会静默失效。
  - **字符串输出全部走调用方缓冲区**（引擎不分配、也不要求调用方释放——跨 CRT/跨 GC 堆释放内存是崩溃级错误）。统一两趟协议：`buffer==NULL || capacity==0` 只查长度，返回值为完整字节数（不含 NUL）；容量不足时写入 `capacity-1` 字节并**在 UTF-8 码点边界截断**（本项目对象名大量是中文，「截断出半个汉字」会在编辑器显示成乱码方块并污染日志检索）。枚举同理但形状不同：`Scene_GetGameObjects` / `GameObject_GetChildren` / `GameObject_GetComponents` 是「填调用方缓冲区 + 返回完整总数」，而不是 `Count` + `At(i)` —— 后者在每帧全量枚举时退化成 O(n²)（刷图游戏上千对象很常见）。这些函数返回的缓冲区天然是**快照**，从 API 形状上杜绝「边遍历边删」。
  - **错误约定与 `Log.h` 同构**：不抛异常（跨 `extern "C"` 抛 C++ 异常 = 进程崩溃）、不 abort（脚本笔误不该让进程消失）、不设 errno。查询失败 → `0`/`false`/中性值；写操作作用于失效句柄 → **静默 no-op**；类型不符（把非刚体当刚体用）→ 写入 no-op + 一条 WARN，但**查询方向刻意保持安静**（脚本里做能力探测是正常写法，每次探测都刷 WARN 会把日志淹掉）。`Log_Write` 用 `"{}"` 把消息当**参数**而不是格式串——否则脚本日志里出现 `{}`/`%s` 就会在引擎内抛 fmt 异常并穿透边界（这条已由冒烟测试硬钉）。
  - **枚举数值作二进制契约钉死**：`ShitLogLevel`（0–5，与 spdlog / C# `ScriptLogLevel` 同序）、`ShitBodyType2D`（0–2，对齐 `RigidBody2D::Type`）、以及 `ShitVector2`/`ShitColor`/`ShitRect` 的 8/4/16 字节布局，全部用 C11 `_Static_assert` 在**编译期**断言。`Color` 是 4×`uint8`，**不是** `glm::vec4`。
  - **第一批（2.2）**：`Log` / `Time`（含负值钳到 0）/ `Input` 全三态 + 动作轴 / `Scene`（名字、代数、对象枚举/查找/创建/从文件加载、系统注册一站式）/ `GameObject`（名字、标签、启用态、层级、销毁、父子、组件增删查与枚举）/ `Component`（存活、类型名、typeId、所属对象）/ `Transform`（位置、缩放、角度制旋转）。
  - **第二批（2.3）**：`Renderer`（zIndex、可见性）/ `SpriteRenderer`（纹理路径、翻转）/ `AudioSource`（路径、播放/停止/暂停、音量钳到 [0,1]、循环）/ `RigidBody2D`（体类型含非法值降级、重力、阻尼、锁定旋转、速度、三种施力、传送）/ `Resource`（资产根读写、路径解析）。
  - **刻意不做（写进头文件末尾，不是遗漏）**：反射字段读写不进本表（C# 读写自己的 `[Export]` 字段是纯托管操作，走 CLR 反射，一次都不用跨语言；把 17 种 `FieldKind` + 容器 + 结构化元素搬过来会得到一个比 `FieldValue` 还复杂的跨语言变体类型，而它服务的场景不存在）；`EventBus` 不跨语言（跨语言 pub/sub 需要事件类型注册 + 载荷编解码 + 退订语义，本质是一套独立的消息 ABI；现在塞一个 `Publish(name, json)` 会发明一套与引擎 `EventBus` **并行**的事件模型，然后两套长期共存——`ARCHITECTURE_ROADMAP.md` §7 明确列为「不要做的事」）。
- **C ABI 冒烟测试 `Tests/capi_smoke.c`（由 C 编译器编译，约 190 条断言）**：Phase 2 的验收核心不是「能调通」而是「头文件真的是 C」。断言覆盖：三处值类型布局与枚举数值、表内**逐字段判空**（指定初始化器允许省略成员，缺填不会编译报错，只能运行时抓）、`structSize` 自洽、表里没有空槽、无场景形态全面降级（纯 C 宿主启动早期就是这个形态）、有场景端到端往返（建对象 → 挂组件 → 设位置 → 读回来 → 枚举 → 销毁）、按名与按全限定名解析到同一组件、未注册类型返回 0、组件枚举顺序稳定（按 typeId 升序而不是 hash 序）、失效/已移除句柄绝不崩且答案自洽、中文名与路径的 UTF-8 原样往返、跨边界日志的占位符安全。
- **`Scene::collectGameObjects()`（引擎）**：返回「正式容器 + 延迟添加队列」的**裸指针快照**。运行态新建对象先进 `m_pendingAdditions`（帧末才并入正式容器），只扫正式容器会让刚创建的对象在整整一帧里查不到——`findGameObjectByName` 与 `hasEnabledCamera` 此前已各自补过这个覆盖，现在统一收口成一个入口。

### 修复

- **`SpriteRenderer::getTexturePath()` 在纹理缺失时返回空串（引擎，既有缺陷，由 C ABI 往返测试暴露）**：`setTexturePath()` 先写 `m_texturePath`（唯一入档的字段），再尝试加载，**只有加载成功**才把路径写进 `m_sprite`；而 `getTexturePath()` 读的是 `m_sprite`。于是纹理暂时不在时：检查器里 "Texture Path" 显示为空（用户以为配置丢了）、按"设了再读回来"的跨语言/脚本调用拿不到已配置的值，而文件里其实好端端存着——且本机开发时"资产暂时缺失"几乎总是命中。新增 `getConfiguredTexturePath()` 返回持久化字段，两者各自诚实（一个答「正在画什么」，一个答「配置的是什么」）。C ABI 的 `Sprite_GetTexturePath` 用后者——对一个「设了再读回来」的跨语言 API 来说，前者是静默失效。
- **`GameObject` 新增持久 ID 字段（引擎）**：`m_uuid` + `GenerateGameObjectUuid()`。这属于**影响 `GameObject` 布局的改动**，增量构建时 MSVC 的依赖追踪会漏掉部分 TU，症状是 `ShitEngineTests` 在本机 SIGSEGV 而 MinGW 全绿——按 `AGENTS.md` 既定做法清掉 `out/build/*/` 下非 `_deps` 的 `*.obj` 全量重编后恢复正常。这条已再次验证记录有效。

### 新增（C# 脚本 SDK，Phase 3.3）

- **C# 脚本 SDK `ShitEngine.Scripting`（托管侧，Phase 3.3 前置）**：新增独立于 CMake 的 .NET 工程 `Scripting/`（`net10.0`，需 .NET SDK 10.0+），交付**用户脚本编译时引用的 API 面**——等价于 `UnityEngine.dll` / `GodotSharp.dll`。**它不含引擎实现、也不 host CLR，当前没有一处 P/Invoke**：引擎将来通过 C ABI（Phase 2）+ `ShitScriptHost.dll`（Phase 3.1）把它加载进来并注入后端，因此跨语言边界的全部不确定性被关在 `Runtime/Backends.cs` 的四个接口（`IWorldBackend` / `ITimeSource` / `IInputSource` / `ILogSink`）里，换 ABI 版本或加缓存层都不用碰上层门面。`TreatWarningsAsErrors` + `Nullable` + `ImplicitUsings=disable` 全开：构建通过即等于零警告，且「这个文件依赖哪个命名空间」在源码里可见（与 C++ 每条 `#include` 都写清同一纪律）。
- **`ScriptBehaviour` 生命周期，命名与 C++ 只差大小写**：`OnCreate` / `OnAttach` / `OnStart` / `OnFixedUpdate(float)` / `OnUpdate` / `OnCollisionEnter|Stay|Exit(GameObject)` / `OnDetach` / `OnDestroy` / `OnAfterDeserialize` / `OnFieldChanged(string)`，与 `Shit::Behavior` 的 `onStart`/`onUpdate`/… **语义与调用时机一字不改**。刻意不跟 Unity 叫 `Update()`、不跟 Godot 叫 `_process()`：一个项目内的钩子名必须唯一，跨语言只允许改大小写——否则脚本作者要在三套名字之间反复查文档。
- **`[Export]` 是 opt-in 的序列化标记（不是 Unity 的 `[SerializeField]`）**：托管侧**必须** opt-in，因为 C# 对象里天然存在绝不该进反射表的东西——每个自动属性的编译器生成字段（`<Speed>k__BackingField`）、`GCHandle`、缓存字典、委托、事件订阅。`[SerializeField]` 的语义是"给私有字段破例"（public 本就自动序列化），照抄它会让 `.scene` 里出现一堆垃圾键、检查器里全是垃圾行。一个特性用命名参数覆盖整个 `FieldMeta`（`DisplayName`/`Tooltip`/`Min`/`Max`/`Step`/`Group`/`ReadOnly`/`SerializeAlways`/`Unit`/`AssetType`），不学 Godot 拆成 `ExportRange`/`ExportGroup`/`ExportTooltip`（GDScript 注解能力有限才需要拆）。**字段与属性都支持**——反射的 `read`/`write` 本就是委托，只支持字段会逼用户写公开可变字段。
- **`FieldKind` / `AssetType` / `KeyCode` 的托管镜像 + 契约测试**：`Scripting/src/ShitEngine.Scripting/Reflection/` 与 `Input/` 下的枚举**数值与 C++ 逐项相等**（`FieldKind` 17 项、`AssetType` 8 项、`KeyCode` = SDL3 扫描码）。`CrossLanguageContractTests` **逐个写死数字**并断言——这是唯一能拦住「静默串类型」的手段（把 `Container=15` 误当 `AssetRef=14` 不会有任何编译错误，表现为检查器显示错误控件、序列化按错误宽度读写）。同组还断言 `Vector2`/`Color`/`Rect` 的 `Marshal.SizeOf` 为 8/4/16 字节：`Color` 是 4×uint8，**不是** `glm::vec4` 的 16 字节浮点（早期 C++ 代码按 16 字节读这个 4 字节结构，越界踩内存）。
- **`ExportScanner`：`[Export]` → `FieldInfo` 描述数据（Phase 3.2 的全部输入）**：扫描 `ScriptBehaviour` 派生类的 `[Export]` 成员，产出 `ScriptTypeDescriptor`（短名/`qualifiedName`/显示名/分组/成员列表）与 `ExportedMember`（`Name`/`Kind`/`ElementKind`/`ElementTypeName`/`Meta`/`Read`/`Write`）。宿主只需把它们逐个填进 `TypeInfo`/`FieldInfo`——**引擎侧一行代码不用改**，C# 字段即获得检查器编辑 / 撤销 / 序列化。与 C++ 侧逐条对齐：资产声明 `AssetType != None` 时提升为 `AssetRef`（非字符串成员则明确降级 `Unknown`，不猜宽度）；`FieldKindMapper` 的判定顺序照搬 `FieldKindOf<T>()` 的三个坑（`bool` 先于整型、`enum` 先于整型、`string` 先于容器——`string` 是 `IEnumerable<char>`）；容器只支持 `T[]` / `List<T>`，**直接嵌套容器（`int[][]` / `List<List<T>>`）与 C++ 的 `vector<vector<T>>` 同样降为 `Unknown`**；写回遵循同一宽容策略（数值类接受任何数值来源，字符串/容器要求 kind 严格匹配，失败时字段保持不变），容器写回先构造临时集合、全部成功才提交。
- **异常隔离 + 连续失败熔断 `ScriptDispatcher`**：所有钩子经 `ScriptDispatcher.Invoke(...)` 派发，脚本抛出的异常**不会穿透到引擎**（跨 P/Invoke 抛异常 = 进程崩溃），转成带完整堆栈的 `ST_CORE_ERROR` 日志。连续失败 3 次即禁用该脚本（`IsDisabledByHost`）——没有熔断的话，一个在 `OnUpdate` 里必崩的脚本会在 144 FPS 下每秒写 144 条完整堆栈，磁盘几小时就满且真正的第一条错误被淹没。编辑器的 `resetAllBehaviors` 对应有 `ScriptDispatcher.Reset`，改完 bug 点播放能重新跑。
- **托管运行时光明面（`GameObject` / `Component` / `Transform` / `ComponentRef<T>` / `Scene` / `Time` / `Input` / `Debug`）**：全部是**不透明整数句柄**语义，**永不悬垂**——对象销毁后 `IsValid` 变假、getter 返回中性值、setter 是 no-op 不抛；`ComponentRef<T>.Get()` 在目标移除后返回 `null`（与 C++ `ComponentRef<T>::get()` 同义）。`Scene.GameObjects` 返回**快照**而不是活视图，从 API 形状上杜绝「边遍历边删」（C++ 侧踩过多次）。`Input` 三态语义与 C++ 一致（`IsKeyDown` = 刚按下、`IsKeyPressed` = 按住、`IsKeyReleased` = 刚松开）——**故意与 Unity 相反**，理由同上：脚本作者跨语言来回切时，用词一致比迁就 Unity 更重要。`GameObject.Transform` 在对象有效但缺 `TransformComponent` 时**抛异常**（引擎不变量被破坏，早炸比晚炸好），其余场合一律返回中性值而非 `null`。
- **托管侧单元测试 `Scripting/tests/`（109 用例）**：`CrossLanguageContractTests`（枚举数值与布局契约）、`FieldKindMapperTests`（映射顺序与拒绝规则）、`ExportScannerTests`（扫描/读写往返/容器/引用/只读/继承/遮蔽）、`ScriptDispatcherTests`（异常隔离/熔断/重置）、`RuntimeFacadeTests`（句柄失效语义/门面转发/未挂载报错）、`ValueTypeTests`（`Vector2`/`Color`/`Rect`/`FieldValue`）。测试**不 mock 框架**，用手写的 `FakeWorld` 实现一个极小的假引擎——断言的是「包装层的语义是否与引擎一致」，用 mock 只会把断言退化成「我调了哪个方法」。`CollectionBehavior(DisableTestParallelization)`：门面是进程级静态状态，并发会让一个用例的 `Detach` 污染另一个。
- **`Scripting/CONVENTIONS.md`：C# 代码规范（命名决策理由的唯一来源）**：逐条对照 C++ 侧规范与 C# 生态惯例，冲突处给出结论和理由。要点：私有字段用 **`_camelCase`**（唯一刻意偏离 C++ `m_` 前缀处——`m_` 在 C# 里没有任何主流代码库使用，且会让 Roslyn 分析器/`dotnet format` 默认规则失效，理由见文档 §2.1）；公开成员 `PascalCase`；常量 `PascalCase`（不用 `k`/`UPPER_SNAKE`）；花括号 Allman、4 空格缩进（`Engine/` 是 Tab、`Editor/` 是 4 空格，跟随 C# 生态取 4 空格）；单行早退守卫不强制花括号（跟随 C++ 侧实际写法）。文档末尾附**与 Unity / Godot 的 10 项差异表**（序列化标记、三个钩子名、输入三态、`transform` 大小写、组件类名靠 `[NativeComponent]` 声明而非同名约定、异常处理策略…），差异全部标明是刻意的。
- **`Scripting/.editorconfig` + `Directory.Build.props`**：机器可执行的排版/命名规则与编译器选项。`dotnet_style_require_accessibility_modifiers = for_non_interface_members`（接口成员按 C# 惯例省略 `public`）、`csharp_prefer_braces = false:silent`（单行守卫不强制，与 C++ 侧一致）、`CA1051`（公开可变字段）在 SDK 里是 warning 而在测试工程豁免（测试夹具刻意模拟「`[Export] public int Lives;` 这种用户写法」——那正是本 SDK 要支持的合法用法）。

- **`FieldKind::Container` / `Struct` 容器字段（引擎，Phase 1.6）**：反射层从此支持 `std::vector<T>`——新增 `FieldKind::Container`（值 = `FieldValue::elements`）与 `FieldKind::Struct`（值 = `FieldValue::members`，有序 `(name, value)` 列表）。`FieldKindOf<std::vector<T>>()` 编译期推导；元素是**反射聚合体**时靠 `SHIT_REFLECT_BODY` 新增的 ADL hidden-friend 探针识别（`IsReflected<T>`），因此不透明类类型（`Sprite`/`SDL_FRect`）仍然落到 `Unknown`，行为与 1.4 之前完全一致。三个实现要点：①**容器没有定长载荷**——`FieldKindSize(Container)` 刻意返回 0，`MakeRawFieldAccessors` 永远拒绝为容器生成裸内存访问器（对 `std::vector` 做 `memcpy` 会双重释放），容器访问器只能由 `TypeInfoBuilder` 从成员指针安装并做真构造/真赋值；②**标量与聚合是两条访问器路径**——`vector<int>` 直接转元素，`vector<AnimatorState>` 必须先查 `TypeInfo` 再逐字段读写，且**每次读写时按名查表**而不是注册时缓存 `TypeInfo*`（类型表在热重载时会就地更新内容）；③**直接嵌套容器刻意不支持**（`vector<vector<T>>` 降为 `Unknown`）——字段只带一层元素描述符，半支持会导致"能读出来、写不回去"的静默丢数据；但"结构体成员是容器"（`AnimatorTransition::conditions`）不受此限。`FieldCodec` 递归编解码：容器 → JSON 数组，聚合体 → JSON 对象；写入先构造临时容器、全部成功才整体提交（避免"前一半新值 + 后一半旧值"）。
- **三处「字符串载体」全部退役（引擎，Phase 1.6）**：`Tilemap::m_gridData`、`Animator::m_animatorData`、`AnimationComponent::m_clipsData` 三处「反射 string 字段 + 手写 JSON/CSV 解析 + 反向同步」模式删除，改为真正的容器字段（`m_tiles` / `m_states`+`m_params`+`m_transitions` / `m_clips`）。连带删除：`Tilemap::parseGridData` / `syncGridData` / `setGridData` / `setGridWidth` / `setGridHeight`、`AnimationComponent::parseClipsData`、`Animator::parseData` 以及服务于载体的六份手写 JSON 映射（`stateToJson` / `stateFromJson` / `parameterToJson` / `parameterFromJson` / `transitionToJson` / `transitionFromJson`）。`syncData` / `syncClipsData` 入口保留（编辑器已按此名调用），语义变为"重建运行时数据 / 标记数据已变更"。这是 `AUDIT.md` §2.1 认定的「最高杠杆重构」落地。
- **旧格式迁移层（引擎，Phase 1.6，向后兼容）**：载体退役是**破坏性格式变更**——旧 `.scene` 里是 `m_gridData` / `m_animatorData` / `m_clipsData`，新代码只认容器字段；不做迁移则打开旧场景**不报错、不崩溃**，只是动画与瓦片静默消失。新增 `Prefab.cpp` 内的 `migrateLegacyCarrierFields`，在 `Prefab::FromJson` 里把旧键解析成新容器格式并**删除旧键**（因此再保存写出的就是新格式，迁移只发生一次）。迁移放在序列化层而非组件内：组件不需要知道旧格式，否则每退役一处载体就永久留下一份历史遗留解析代码。实测三个真实旧场景正确迁移（48 个瓦片、3 状态/3 参数/4 转换含嵌套条件、2 个剪辑含 4 帧序列逐项完好）。
- **`FieldKind::AssetRef` + `FieldMeta::assetType`（引擎 + 编辑器，Phase 1.7）**：新增 `AssetType` 枚举（`None`/`Any`/`Texture`/`Audio`/`Font`/`Animation`/`Scene`/`Prefab`）与 `FieldMeta::assetType`，显式声明「这个 `std::string` 字段指向什么资产」，取代检查器此前靠**字段名关键字猜**（`pathSpecForFieldName`）的做法。**载荷仍是 `std::string`**——这是 1.7 的核心取舍：今天内部仍存路径，先把"这是一个资产引用"这个**语义**立起来；将来做 GUID + `.meta` 资产数据库时只改 `ReadRawValue`/`WriteRawValue` 的实现，字段写法/注解/序列化格式/检查器**全都不用动**。细节：`FieldValue` 的 `kind` 对资产字段返回 `String` 而**不是** `AssetRef`（`FieldValue` 是"值"，`AssetRef` 是"字段语义"；若值里也标记，`FieldValueToNative<std::string>` 会拒绝写回 → 读得出写不回）；提升由元数据驱动（`TypeInfoBuilder::Register<T>()` 见 `assetType != None` 才提），因此 `UIText::m_text` 仍是 `String` 而 `m_fontPath` 是 `AssetRef`。已标注 5 个字段：`SpriteRenderer`/`Tilemap` 的 `m_texturePath`、`AudioSource::m_audioPath`、`UIText`/`UITextInput::m_fontPath`。检查器改为**声明优先、命名兜底**（`pathSpecForAssetType` 先看注解，无注解才退回名字关键字），字段改名不再让控件降级。
- **检查器字段控件注册表（编辑器，Phase 1.8）**：新增 `Editor/fieldwidgets.{h,cpp}`——`registerFieldWidget(kind, factory)` / `fieldWidgetFactoryFor(kind)` 的运行时表，替代 `Inspector::addFieldRow` 里的 `switch (effectiveKind())` 硬编码链（该 switch 与所有 `case` 已从 `inspector.cpp` 消失）。工厂产出 `FieldWidgetResult{widget, readback}`，输入 `FieldEditContext`（已封装 `write` / `mutate` / `commit`——三者都夹着撤销栈 begin/commit 与宿主 `onFieldChanged` 通知，这类时序只应写一次）。**加一种 `FieldKind` 现在只需注册一行工厂，检查器一行不改**——1.7 的 `AssetRef`（复用 `stringWidget`）与 1.6 的 `Container` 控件都是这样接进去的。容器控件刻意是**只读摘要**（`N 个元素: a, b, c …`）：可编辑列表 UI 需要"增删元素 + 逐元素展开表单"，不是 `QFormLayout` 一行能容纳的，且容器无定长载荷、写回要整段替换，让用户编辑 JSON 会绕过所有校验；实际编辑已有专用面板（视口刷图 / AnimationDock / AnimatorDock）。附带修复：`RefFieldWidget` 此前在写值**之后**才发撤销信号，导致撤销栈 before 快照拍到改后状态 → **组件引用字段的修改从不进撤销栈**，现经统一 `ctx.write`（begin 在写值前）可正常撤销。
- **容器与迁移测试组 `Tests/test_container.cpp`（16 个用例）**：覆盖容器 kind 与访问器齐备、旧载体字段已彻底移除、标量元素类型正确（`Tilemap::m_tiles` 元素 = `Int32`）、聚合元素按 `TypeInfo` 逐字段编解码（成员名必须都在字段表里）、嵌套容器往返（`AnimatorTransition::conditions`）、`Animator` 三张表整体往返、`AnimationComponent` 剪辑往返（含帧数组三层容器）、拒绝形状不匹配 JSON（不留半新半旧）、空容器往返、**元素类型名跨编译器稳定**（`elementTypeName` 必须是能被 `TypeRegistry::Get` 命中的裸名——MSVC 的 `typeid().name()` 是 `"struct Shit::X"`，不剥干净会让聚合元素读成空对象、MinGW 绿 MSVC 红），以及完整旧格式迁移组（`m_gridData`→`m_tiles`、`m_animatorData`→三张表、`m_clipsData`→`m_clips`、迁移后旧键消失、损坏载体不崩溃）。

- **稳定类型身份 `TypeId`（引擎，Phase 1.1–1.3）**：`TypeInfo` 新增 `uint32_t typeId`（`TypeRegistry` 注册时单调分配、**永不复用**）与 `std::string qualifiedName`（命名空间限定名），并新增 `TypeRegistry::GetById` / `TypeIdOf<T>()` / `typeIdOf(type_index)` 三个查询入口。这是「未来支持 C# 脚本」的第一块基石——`std::type_index` 是进程内 RTTI 地址，跨 DLL/跨编译器不稳定，**C# 侧根本没有对应物**；换成稳定数字 ID 后 C++ 组件与将来的托管组件走同一条身份通道。三条实现细节值得注意：①**未注册类型也能拿到 ID**（惰性预分配并记账，注册时沿用），因此「反射表尚未初始化就挂组件」（插件早期挂载、测试夹具）不会把所有组件塌进 0 号槽；②**热重载保持身份**——`qualifiedName → typeId` 有一份永不清理的账本，插件卸载再加载时同名类型拿回原 ID，已加载场景中的组件不会失去类型；③**重复注册就地更新并保留原 ID**（`TypeInfo` 地址不变），供插件重载刷新注册信息。
- **`GameObject` 组件容器与 `Scene` 系统表改用 `typeId` 作键（引擎，Phase 1.2）**：`unordered_map<uint32_t, unique_ptr<Component>>` 取代 `type_index` 键，新增 `Component::getTypeId()` / `System::getTypeId()`（挂载时由 `GameObject` / `Scene::registerSystem` 写入）。`getComponent<T>()` 变为「`TypeRegistry::TypeIdOf<T>()` 一次哈希 → map 查」，多一次哈希，此量级无感。新增 `GameObject::removeComponentById(uint32_t)` 作为非模板移除入口（编辑器检查器已迁移）；旧 `removeComponent(std::type_index)` 保留为兼容包装，内部先按 `typeid` 定位再按实际持有的 typeId 移除。
- **跨命名空间同名类型可共存（引擎，修复 `AUDIT.md` S5）**：`TypeRegistry` 注册键从裸类型名改为 `qualifiedName`，并保留裸名索引作为 `.scene` 向后兼容兜底（`Get(name)` 先查限定名、再回退裸名）。裸名冲突时**保留首个并 WARN**，不再静默覆盖——旧行为下插件类与引擎组件同名会让引擎 `TypeInfo` 被替换、`.scene` 保存丢组件。ReflectionScanner 相应改为输出限定名（`ReflectType(name, size, "Shit::X")`）并**保留**基类的命名空间前缀（不再主动剥离，跨命名空间继承可精确解析）。
- **`FieldKind` + `FieldValue` 跨语言字段契约（引擎，Phase 1.4）**：新增 `Reflection/FieldKind.h`——`FieldKind` 枚举（`Bool`/`Int32`/`Int64`/`UInt32`/`UInt64`/`Float`/`Double`/`String`/`Vector2`/`Color`/`Rect`/`Enum`/`ComponentRef`/`Unknown`）描述字段的**语义类别而非 C++ 类型**，配套与内存布局无关的中立载体 `FieldValue`。此前「字段 → JSON」「字段 → 检查器控件」两处都在比字符串（`field.typeName == "Vector2"`），这在纯 C++ 世界里勉强能用，但 ①libclang 解析模板失败时会把 `std::vector<int>` 的拼写退化成 `"int"`（审计 S3），只有 `size` 还可信；②**托管字段没有 C++ 类型**，`Player.cs` 的 `float Speed` 在 C++ 侧没有 `typeName` 可拼，C# 的 `float` 必须能映射到同一个 `FieldKind`，否则序列化/检查器要为托管字段再写一遍全部分支。`FieldKind` 就是那条映射：C++ 侧由编译器从成员类型推导（`FieldKindOf<T>()`，零字符串），C# 侧由 `[Export]` 特性的 CLR 类型映射到同一枚举。
- **`FieldInfo` 增加 `kind` + `read`/`write` 访问器（引擎，Phase 1.4）**：`FieldInfo` 新增 `FieldKind kind` 与一对 `std::function` 访问器，以及统一入口 `ReadValue(obj)` / `WriteValue(obj, value)`。访问器由 `TypeInfoBuilder` 从成员指针**自动安装**——`installMemberAccessors` 用 `FieldKindOf<M>()` 在编译期推导 kind 并捕获成员指针解引用，因此 **30 个已提交的 `.gen.h` 无需任何改动**（生成代码里本来就有成员指针，信息完整），插件侧也不必重扫。这个设计让「值在哪里」变成可替换的：原生字段的访问器是成员指针解引用，托管字段的访问器由脚本宿主提供（内部走 CLR 反射/GCHandle），**下游代码完全分不出差别**——这是 Phase 3 不需要改动 `Prefab` / `SceneSerializer` / `Inspector` 的原因。同时 `PropertyInfo` 也补上 `kind`，`FieldCodec` 新增属性级 `ToJson(prop, obj)` / `FromJson(prop, obj, j)`，**删除了 `Prefab.cpp` 为属性单独维护的第二份类型白名单**。
- **类型身份测试组 `Tests/test_type_identity.cpp`（17 个用例 / 190 条断言）**：覆盖 ID 非零/唯一/可反查、`TypeIdOf<T>()` 与注册表一致、未注册类型惰性分配且稳定、`qualifiedName` 与裸名解耦、组件挂载后 `getTypeId` 与反射表一致、不同组件占用不同槽位、系统表同源、**卸载其他类型后 `TypeInfo` 地址不变**（Phase 1.3 核心收益）、**卸载后重注册拿回原 ID**（热重载语义）、重复注册保留原 ID、跨命名空间同名共存、卸载基类后子类 `baseType` 断链而非悬垂。
- **`FieldKind` 测试组 `Tests/test_field_kind.cpp`（21 个用例 / 280 条断言）**：覆盖编译期 kind 推导（含 `bool` 必须早于整型判定、cv 限定不能落到 `Unknown`）、`FieldKindSize` 与 `sizeof` 一致、运行时按类型名回退推导、**类型名与宽度不符时一律 `Unknown`**（审计 S3 的正面对抗：`"int"` 配 24 字节必须拒绝）、未知类型仅 4 字节时兜底为枚举（与旧行为一致）、属性推导不做 4 字节兜底、裸内存访问器按 kind 正确往返、`WriteRawValue` 对 `std::string` 做真赋值而非 `memcpy`、**引擎内每个受支持字段的 kind 与访问器齐备**、不透明字段（`SDL_FRect`/`Sprite`/`GameObject*`）保持 `Unknown` 且无访问器、**访问器与 `GetFieldPtr` 直读逐字段对拍**（两条路分叉会让序列化读到别的字段——不崩溃、不报错、只是数据静默错位，这是本次重构最隐蔽的风险点）、属性经 `FieldCodec` 往返（原 `Prefab` 第二份白名单的职责）、全类型扫描确认「有访问器则 kind 必非 `Unknown` 且宽度自洽」。
- **检查器迁移到 accessor，并合并两份重复的字段编辑器（编辑器，Phase 1.5）**：`Editor/inspector.cpp` 的读写全部改走 `FieldInfo::ReadValue` / `WriteValue`，`GetFieldPtr` + `reinterpret_cast` 从该文件彻底消失（唯一残留是注释）。这一处改动的收益超出「换个读写入口」：
  - **组件页与系统页的字段编辑器合并成一份**。此前 `addFieldRow`（`Component*`）与 `addSystemFieldRow`（`System*`）是两份几乎逐行相同的实现，各有一份 `if (typeName == "float")` 链。合并方式不是模板化（那会把 `onFieldChanged` 的分派散到调用点），而是引入 `FieldHost` 把宿主抽象成 `void*` + 三个回调（`notifyChanged` / `onEditBegin` / `onEditCommit`），两页从此共用同一个 `switch (effectiveKind())`。
  - **属性行不再是一套独立控件**。`addPropertyRow` 此前只支持 `float` / `int` / `bool` / `std::string`，`Vector2` / `Color` / 枚举属性**根本没有控件**（只显示 `<Type>`）。现在把 getter/setter 包成一个虚拟 `FieldInfo`（`read` 走 `prop.getter` + `ReadRawValue`，`write` 走 `WithRawValue` + `prop.setter`）交给同一个编辑器，**属性自动获得字段的全部控件类型**。
  - **补上三类此前没有控件的字段**：`Color`（`QColorDialog` + 按亮度自动切换文字颜色的色块按钮）、`Int64`/`UInt32`/`UInt64`（`QSpinBox` 只有 `int` 宽，装不下 `int64` 与 `uint32` 上界，改用带正则校验的 `QLineEdit`）、`Rect`（四分量 SpinBox）；`Double` 从「落到 `float` 分支」改为独立分支（原实现按 3 位小数显示 `double`）。
  - **未注解的枚举从只读变成可编辑**。此前只有带 `SHIT_ENUM` 常量表的枚举才渲染下拉，`TextAnchor` / `RigidBody2D::Type` 这类落到兜底分支显示 `<TextAnchor>`。现在无常量表时退化为按底层 `int32` 编辑的 SpinBox——比只读有用，宽度由 `kind` 保证，同样安全。
  - **`RefFieldWidget` 的宿主类型从 `Component*` 放宽到 `void*`**，读写由 `memcpy(GetFieldPtr)` 改为 `ReadValue` / `WriteValue`。托管组件的引用字段值不在 C++ 对象内存里，走访问器后这个控件对托管组件**直接可用**；新增 `sceneOwner` 参数与宿主对象分离（系统字段无场景归属时传 `nullptr`，控件退化为只读显示）。
  - **只读判定多了一条来源**：`readOnly = meta->readOnly || !f.write`。少了后半条，无 setter 的属性 / 不透明类型会被渲染成可编辑控件，用户输入被 `WriteValue` 返回 `false` 后**静默丢弃**——看起来能改、实际改不动，比只读更糟。
  - **`UndoStack` 未改动**：它的快照来自 `SceneSerializer::toJson`，序列化层在 1.4 已改完，撤销栈拿到的是同一份 JSON；`SnapshotFn` 签名与字段访问器毫无交集，"改走 accessor"对它是空操作。
- **检查器契约测试组 `Tests/test_inspector_contract.cpp`（6 个用例 / 218 条断言）**：核心一条是**对引擎里每一个可编解码字段做「读→写→读」全量往返**，要求值逐字节不变（浮点用 `==` 而非 `Approx`——往返是同一个值的搬运，任何偏差都说明读写宽度或类型不对称；检查器此前的写回类型由代码里的 `if` 分支保证，现在由 `kind` + 访问器保证，某个字段 kind 推导有误就会**静默写入错误的值或宽度**，不崩溃、不报错）。其余覆盖：检查器每种控件产出的 `FieldValue` 形状都能写回真实引擎字段（`Color`/`UInt64`/`Enum` 等 1.5 新增控件）、不可写字段被正确识别、属性代理的读写与 getter/setter 等价、检查器写值路径与序列化路径产出相同状态、枚举字段的当前值必须在常量表里（否则下拉显示假值）。
- **单元测试基础设施（工程化）**：引入 **doctest**（单头文件，`Tests/` 目录）+ `ctest` 集成（`BUILD_TESTS` 默认 ON）。**144 个用例 / 1615 条断言**，全部不需要 `SDL_Init` / 窗口 / GPU（CI headless 可跑），覆盖七条最易回归的契约：
  - **反射元数据一致性**：类型 `size` 与 `sizeof` 一致、字段 `offset/size` 不越出对象范围、`typeIndex` 与名称索引指向同一 `TypeInfo`、引用字段宽度恒为 8、有工厂的组件类型确实能创建——这些错位会导致 `memcpy` 按错误偏移写入（内存破坏级），此前**没有任何自动化手段能发现**；
  - **字段语义契约**：`FieldKind` 编译期推导、宽度守卫、访问器与直读对拍（见上）；
  - **检查器契约**：全字段读→写→读往返无损、控件形状可写回、不可写字段识别、属性代理等价（见上）；
  - **容器与旧格式迁移契约**：容器 kind/访问器/元素描述符、聚合元素逐字段编解码、嵌套容器、空容器往返、元素类型名跨编译器稳定、三处旧载体正确迁移且旧键消失（见上）；
  - **序列化往返**：对象名/tag/active、父子层级（parent 下标）、Transform 字段、纹理路径、组件 UUID、重复往返不漂移、非法条目占位不错位、未注册组件跳过不崩；
  - **固定步时序**：60Hz 节拍、单帧最多 3 步、高/低帧率下的步数分布、长卡顿后不爆发、暂停/清零语义、非法参数回退；
  - **对象模型语义**：组件唯一性、active 级联、generation 递增时机、跨场景/自环父级拒绝、延迟销毁；
  - **资源路径解析**：绝对路径原样、资产根命中/未命中回退、切换资产根、失败不缓存。
  CI 新增独立 `test` job（Linux headless，最快反馈），并在四平台构建 job 各跑一次 `ctest`——同一套断言会在 MSVC / MinGW / GCC / Clang 四种 ABI 下验证反射偏移，这是单平台本地开发无法覆盖的。
- **`Shit::RegisterEngineReflectedTypes()` 公开入口（引擎）**：`Engine/generated` 是引擎 PRIVATE include，外部 TU 无法直接调 `RegisterAllReflectedTypes()`。新增该 `SHIT_API` 入口后，单元测试与未来的托管脚本宿主都能在「只初始化反射表、不拉起 SDL/窗口」的前提下使用引擎——`Game::Init()` 内部改为调用它，行为不变。
- **固定步长脚本驱动 `Behavior::onFixedUpdate(float)`（引擎）**：把固定步循环从 `PhysicsSystem2D` 内部提升到 `Scene` 层——`Scene` 以固定节拍（60Hz、单帧最多 3 步防死亡螺旋）按系统优先级调用新的 `System::fixedUpdate(fixedDt)` 虚钩子（默认空实现）：`BehaviorSystem` 在其中补跑 onStart 并驱动 `Behavior::onFixedUpdate`，随后 `PhysicsSystem2D` 步进一次并派发该步接触事件——脚本施力/设速与物理模拟严格同拍（Unity FixedUpdate 模型），不再受渲染帧率影响；高帧率下部分渲染帧不执行固定步属预期行为。全局暂停时固定步整体冻结，编辑器单步调试照常可用；未覆写 onFixedUpdate 的行为零成本。**行为变更**：碰撞回调改为每固定步派发一次（原先整帧聚合派发）——Enter/Exit 触发时机不变，Stay 从每渲染帧变为每固定步一次
- **`FieldMeta::serializeAlways` 元数据（引擎）**：`SHIT_META` 新增「只读但仍序列化」标志——`readOnly` 的语义从此只是"编辑器显示"，不再决定是否落盘；序列化载体类字段（如 `Tilemap::m_gridData`）标注后经 `Prefab::Capture` 正常持久化。扫描器对 `SHIT_META(({...}))` 结构化原文只透传，无需改扫描器
- **CI 反射代码一致性 job（工程化）**：`check-reflection` 以 `BUILD_TOOLS=ON` 重新生成 `.gen.h` 并与已提交版本 `git diff --exit-code` 对比——"改了 SHIT_REFLECT 头而忘记重生成"（其余 job 用 BUILD_TOOLS=OFF 编译、照样绿，但 FieldInfo 偏移会与实际结构错位 → 编辑器/序列化按错误偏移 memcpy）从此直接红
- **动画帧跨图集（编辑器）**：Dope Sheet / Animation 窗口统一到 `frameSprites` 单一真值，缩略图按每帧自己的 (texturePath, 源矩形) 切块——一个剪辑的各帧可来自不同精灵图（Unity 式帧引用 Sprite），新格式 `.anim` 从此可在编辑器完整编辑与播放

### 变更

- **`.scene` / `.prefab` 里瓦片、状态机、动画剪辑的存储格式变了（引擎，Phase 1.6，**行为变更**）**：`Tilemap` / `Animator` / `AnimationComponent` 的变长数据从「JSON 字符串载体的一个字符串值」变为「JSON 数组/对象」。**旧文件自动迁移**（见新增里的迁移层），但反之不成立：用新版保存过的场景无法被 1.5 及更早版本正确读取（旧版只认 `m_gridData` 等键）。`m_gridData` 的迁移还会**同时改写** `m_gridWidth` / `m_gridHeight`（旧 CSV 里带尺寸头，新容器需要它们一致，否则 `ensureTileBuffer` 会截断瓦片）。
- **检查器容器字段为只读摘要（编辑器，Phase 1.6）**：`m_tiles` / `m_states` / `m_clips` 等在属性面板显示为「N 个元素: …」而不提供编辑控件。此前它们以只读字符串形式展示一段 JSON（`Grid Data` / `Animator Data` / `Animation Clips`），现在字段名与形态都变了；实际编辑仍走视口刷图工具 / AnimationDock / AnimatorDock。
- **组件引用字段的修改现在会进撤销栈（编辑器，Phase 1.8，**缺陷修复**）**：`RefFieldWidget` 此前在写值之后才发撤销信号，撤销栈的 before 快照拍到的是改后状态，begin 与 commit 相等 → 引用字段的修改从不入栈。现在改走检查器统一的 `write`（begin 在写值前），拖拽/清除引用均可 `Ctrl+Z`。

- **`FieldCodec` 类型分派从「比类型名」改为「查 `FieldKind`」（引擎，Phase 1.4）**：`ToJson` / `FromJson` 内部改为 `field.ReadValue(obj)` → `ToJson(FieldValue)`，公开签名保持不变，因此 `Prefab` / `SceneSerializer` 的调用点零改动。分派依据从不可信的字符串（libclang 解析失败会退化，审计 S3）换成注册时推导的 `FieldKind`，宽度守卫从「每个分支各写一遍 `field.size == sizeof(T)`」收敛到 `FieldKindSize(kind)` 一处。**行为兼容性经真实场景验证**：加载 `Runtime/Scenes/Preview.scene` 后重新序列化，与原文件逐字段一致（组件顺序按类型名排序是既有行为，加载按名查找、无功能影响）。
- **`FieldInfo` 手工构造路径保留类型名回退推导（引擎，Phase 1.4）**：`FieldInfo` 是公开结构体，插件、单元测试、编辑器都可能手工构造它（只填 `typeName` / `offset` / `size`），那类字段的 `kind` 会是默认的 `Unknown`。新增 `effectiveKind()`——`kind` 未设置时按 `FieldKindFromTypeName(typeName, size)` 回退推导，用的正是旧实现的判定逻辑。**因此手工构造字段的行为与重构前完全一致**；只有走 builder 注册的字段才享受编译期精确推导（不透明类型不再有「4 字节就按 int32」的风险）。
- **`TypeRegistry` 存储改为 `std::vector<std::unique_ptr<TypeInfo>>`（引擎，Phase 1.3）**：此前用 `std::deque<TypeInfo>`，中段 `erase` 会让其后**所有**元素的地址改变——`unregisterType` 必须重建全部索引并重连所有 `baseType` 指针（旧实现有整整 40 行在打这个补丁），而任何下游缓存的 `TypeInfo*` 依然会悬垂。换成 `unique_ptr` 后元素地址永久稳定，删除只销毁被删的那一个，索引与指针全部不受影响。`unregisterType` 因此从「重建索引 + 全量重连」简化为「摘索引 + 重连刚失基的类型」。
- **ResourceManager 模板化重构（引擎，破坏性）**：统一入口改为 `ResourceManager::Load<T>(key...)`——返回封装资源指针（懒加载，`->get()` 取底层句柄），配套 `Find<T>`（仅查询）/ `Unload<T>` / `Clear<T>`；缓存键由 `ResourceTraits<T>` 特化描述（内置 Texture/Audio 字符串键、Font 的 FontKey 复合键，`Load<Font>("a.ttf", 24.f)` 直传即可），类型注册表按 type_index 懒建缓存——新增资源类型继承 `Resource` + 特化 traits 即自动接入缓存/`GetResourceByUuid`/全量清理，管理器零改动。**删除旧 per-type 门面** `LoadTexture/GetTexture/GetTextureAsset/UnloadTexture/ClearAllTextures/ClearTexture/LoadAudio/GetAudio/GetAudioAsset/UnloadAudio/ClearAudio/LoadFont/GetFont/GetFontAsset/ClearAllFonts/ClearFont`（引擎内 14 处调用点已迁移；Editor 仅用 SetAssetRoot 不受影响）；`Init/Destroy/SetAudioMixer/SetAssetRoot/ResolveAssetPath/GetResourceByUuid` 签名不变。行为语义保持：懒加载、失败不缓存下次重试、资产根两级回退、Audio mixer 注入时机
- **构建 stamp 出库 + 文档纠偏（工程化）**：`.reflect-engine-stamp`/`.reflect-stamp` 从 Git 移除并 ignore——全新 clone 时 stamp 与头文件同批 checkout、mtime 关系不确定，会让 Ninja 误判「输出已最新」而跳过扫描、沿用陈旧生成代码；根 CMake 警告/AGENTS.md/CLAUDE.md/ROADMAP.md 共 8 处「BUILD_TOOLS=OFF 时运行 run-reflectionscanner」的不可用指引改为「重新配置 -DBUILD_TOOLS=ON」（该目标仅在 ON 配置下存在）；AGENTS.md/CLAUDE.md 帧率机制描述更正为内联混合等待（原写 `SDL_AddTimer`，代码中已无此调用）；Editor/CMakeLists 最低版本 3.5→3.20、project 版本 0.1→1.4.2 对齐引擎；CMakePresets 移除硬编码本机 ninja 路径；总入口 `ShitEngine.h` 补 `EngineContext.h`（文档化多实例 API 此前无法经唯一入口使用）；Runtime POST_BUILD 注释与实现对齐；Release 创建改为 release.yml 统一创建、四平台 job 等待后只上传（防并发 create 竞态丢 CHANGELOG 正文）

### 修复

- **全源码审计修复（引擎 + 编辑器，完整清单见 `AUDIT.md` §4；Critical/High 均经人工逐条复核）**：
  - **Tilemap 瓦片数据每次保存全丢（Critical）**：`m_gridData` 载体字段标了 `.readOnly = true`，而 `Prefab::Capture` 对 readOnly 字段跳过 → 瓦片从不落盘、重载全部归 -1；新增 `serializeAlways` 元数据豁免（readOnly 与"是否落盘"语义分离）
  - **AnimFrame 双真值回归（Critical×2，AnimFrame 改造引入）**：编辑器读侧只认 `frames`——新格式 `.anim` 在编辑器整体失效、拖帧追加清空原动画、拖动排序写回旧顺序；编辑器（DopeSheetWidget/AnimationDock）统一到 `frameSprites` 单一真值，`frames` 同序保留
  - **Dope Sheet 拖动排序 off-by-one（High）**：`to` 已排除自身再减 1 属双重校正 → [A B] 两帧永远无法互换、向右拖动落点提前一格；改 `ins = std::clamp(to, 0, n-1)`
  - **插件卸载不清理注册系统 → UAF（High）**：`loadProjectConfig`/`unloadPlugins` 缺"卸载前清理插件注册的系统"（热重载路径已有）——场景挂插件 System 时 `UnloadAll` 释放 DLL 后下一 tick `m_systems[i]->update()` 虚调用进已释放模块；两条路径复用同款清理段
  - **检查器名称/Tag/路径字段每帧 setText 抹掉输入（High）**：预览 60fps 回读对「提交仅在 editingFinished」的控件无条件回写，输入一个字符 ~16ms 后被旧值覆盖，改名/改 Tag/手输路径基本不可用；回读前加 `hasFocus()`/`isEditing()` 守卫（与 animatordock 同款）
  - **程序化选中不清旧选 → 批量删除误删（High）**：`selectObject`/右键用 `Select`（Qt 合并语义）——连续点选在树里累加多行高亮，Del/右键批量删除把之前点过的全部对象删掉；改 `ClearAndSelect`，右键点已选中项保留多选（Windows/Unity 语义）
  - **播放中 Ctrl+S 保存运行态场景（High）**：`saveScene` 无 isPlaying 检查 → 物理瞬态位置、运行中生成/销毁的对象被写盘；先停再存（newScene/openScene 同款守卫）
  - **损坏 .prefab 异常穿透 → 编辑器 terminate（High）**：`Prefab::fieldFromJson` 逐分支加类型守卫（类型不符跳过该字段而非抛 nlohmann 异常——对齐 .scene 头注释"仅跳过对应对象"承诺）；`instantiatePrefab` 包 try/catch 并关闭撤销事务
  - **viewport 鼠标/按键路径缺 containsGameObject 校验（Medium）**：全部绘制路径都有校验、唯独鼠标/F 键没有——停止播放到下一帧同步的 ~16ms 窗口内点击即 UAF；补同款校验
  - **Tilemap tileId 无上界 → 每帧错误刷屏（Medium）**：手改/损坏网格数据的越界 id 使 `src` 越出纹理，SDL 拒绝并置错；渲染前钳制到纹理容量
  - **播放输入转发粘键（Medium）**：组合键期间 KeyRelease 被 Ctrl 过滤丢弃（按住 W 再按 Ctrl，松 W 后引擎三态永久粘住）；释放不按 Ctrl 过滤（多余 KEY_UP 对未按下键无害）；Alt+Tab/失焦时对引擎当前按下键补发 KEY_UP
  - **SDK 导出包 Debug/MinGW 不可用（High，工程化）**：`ShitEngineConfig.cmake.in` 按已废除的 `-d` 后缀查找引擎 DLL（引擎统一命名 `ShitEngine.dll`），MinGW 分支还期望 `lib` 前缀；实测 SDK 里历次 install 残留的陈旧同名文件会被静默链接。配置模板改统一命名 + install 前清理陈旧引擎 DLL 变体
- **全源码审查修复 6 处 BUG（引擎 + 编辑器）**：
  - **物理碰撞事件低帧率丢失（高）**：固定步进循环一帧最多跑 3 个子步，但接触事件只在循环外取一次——Box2D 的事件缓冲每次 `b2World_Step` 都会清空，多子步帧前面子步的 Begin/End 事件全部静默丢失。新增 `PhysicsSystem2D::collectContactEvents` 移入子步循环逐步收集，Enter/Stay/Exit 派发语义不变
  - **编辑态删除对象不级联子物体（中）**：运行态 `removeGameObject` 走 `destroy()` 级联标记整个子树，编辑态只删对象本身、子物体被遗留提升为根——同一 API 两种语义。编辑态对齐级联销毁（含 `removeGameObjectByName`）；批量删除/清场循环中已随父级销毁的指针只与容器比对、绝不解引用
  - **Tilemap 损坏数据崩溃（中）**：`parseGridData` 不防御负数网格尺寸，`size_t(-1)*N` 回绕成天文数字使 `resize` 抛 `bad_alloc` 直接崩掉场景加载；尺寸现钳为非负
  - **`.anim` 资产加载绕过资产根（中）**：Animator 是唯一不走 `ResourceManager::ResolveAssetPath` 的资源读取路径，项目相对路径的状态资产在播放态加载失败；已统一
  - **碰撞体材质字段检查器直写不同步（中低）**：Density/Friction/Restitution 是可编辑反射字段，但 `onFieldChanged` 只处理 Size/Radius，改动到组件重建前不生效；已补同步分支（Box/Circle 两处）
  - **cmake 缺失时脚本构建器永久卡死（中，编辑器）**：Qt 的 `FailedToStart` 之后 `finished()` 不会再发出，`ScriptBuilder` 原 errorOccurred 处理只报错不清理 `m_process`，此后每次构建都报「已有构建进行中」直到重启编辑器；已在配置/编译两处处理器中自行清理进程状态

### 移除

- **清理 Examples 残留引用**：`Examples/` 示例工程已随 ffa1a5a 删除，本次清掉全部残留——CMakePresets.json 与 CI 工作流中失效的 `BUILD_EXAMPLES` 变量（4+4 处）、`.gitignore` 的 `Examples/bin|lib/`、Runtime 默认启动场景改回现存 `Scenes/Preview.scene`（原指向已随示例删除的 PhysicsTest.scene）、Runtime/CMakeLists.txt 注释与 ReflectionScanner 文档注释中的 ExamplePlugin/Examples 提及、AGENTS.md/CLAUDE.md 架构图与插件架构节的示例路径、`.devin/wiki.json` 页面元数据改写为 SDK 集成；历史版本条目与 ROADMAP 按「记录当时状态」惯例保持原样

## [1.4.2] - 2026-08-22

### 新增

- **Resource 基类 + 统一资源缓存（引擎重构）**：`Shit::Resource` 基类（路径/加载状态/错误信息/会话级 uuid）+ `Texture`/`Font`/`Audio` 子类封装 `SDL_Texture`/`TTF_Font`/`MIX_Audio`；`ResourceCache<Key,Res>` 模板统一「查缓存→加载→插入→回收」——原 TextureManager/FontManager/AudioManager 三份 ~150 行复制粘贴折叠为 ResourceManager 内三个缓存（门面 `GetTexture/GetFont/GetAudio` 签名不变，调用方零改动）；顺手修正 Font/Audio 把缓存未命中误打 ERROR 的日志级别；新增 `GetTextureAsset/GetFontAsset/GetAudioAsset`（访问状态/错误/uuid）与 `GetResourceByUuid`（会话内查询，为将来热重载留口；持久化资产 uuid 注册表按决策暂不做）。所有权：缓存 unique_ptr 独占、调用方借用裸句柄，集中销毁顺序保持（将来热重载走原地 reload 换内部句柄）
- **资产根解析（引擎）**：`ResourceManager::SetAssetRoot` + `ResolveAssetPath`——相对路径先按资产根解析、未命中回退进程 cwd（Runtime `resource/...` 场景零影响）；编辑器打开项目时资产根=项目根，项目内相对路径资产从此可直接加载
- **资源路径字段统一体验（编辑器）**：新 `PathFieldWidget` 复合控件（`[路径框][✕][…浏览]`）——**字段级拖放**（按扩展名过滤，拖到哪个字段填哪个）、**浏览选择**（QFileDialog 按字段语义过滤：图片/音频/字体/.anim/.scene/.prefab）、手输相对/绝对统一解析；字段语义按字段名关键字推导（texture/sprite/sheet/tileset/icon/audio/sound/music/font/anim/clip/scene/prefab），覆盖 SpriteRenderer/Tilemap/UIText(Input)/AudioSource 等全部路径字段，一次一提交接撤销栈+dirty；**面板级拖拽兜底**（P31 恢复——曾实现后被反射重写提交误删，从 git 历史找回并适配 Tab 结构：拖到面板空白按扩展名匹配，未知扩展+唯一 string 字段兜底）
- **统一路径服务 `Editor/assetpaths.h`**：`toRelative/toAbsolute` 一对函数（项目根注入），替换 Animator/Animation/SpriteSheet/Tileset 四份分歧实现（TilesetDock 补项目根感知）；**新写入路径统一相对项目根存储**（逃逸/无项目落绝对；旧场景绝对路径双向兼容，导出器本就兼容两种格式）
- **P34 回归修复**：场景树 Ctrl+F 名称过滤框 + 检查器组件/字段搜索框（被 ffa1a5a 误删，恢复并适配 Inspector Tab 布局——搜索框挂组件页顶部、按组件行区间整块显隐）
- **编辑器便捷操作 7 项**：**F 键聚焦**选中对象（视口帧化：编辑相机对准对象+包围盒调 zoom）；**Ctrl+D 原地复制**对象（复用内部剪贴板粘贴路径，重名去重+同父+选中副本）；**状态栏常驻信息**（选中对象名 + 鼠标世界坐标，每帧刷新）；**播放/停止自动切换视口 Tab**（▶ 自动切运行视口、■ 切回场景视口）；**滚轮缩放锚定鼠标光标**（原以相机中心缩放，光标处物体会漂）；**Ctrl+P 暂停/继续**、**Ctrl+Shift+P 单步**（暂停态推进一帧，`EnginePreview::singleStep`）

- **属性面板 Tab 化 + 对象属性编辑 + 资源类型图标（编辑器 + 引擎，参考 Unity）**：
  - **Inspector 双页 Tab**：「组件」（对象属性 + 组件字段 + Add Component）/「系统」（场景系统列表 + 系统属性）两页常驻，选中对象自动切组件页；播放态两页只读但仍可切换查看运行时值；系统页回读与组件页回读分开管理（重建系统页不再清掉组件页回读），系统列表签名检测不再依赖未选中态（选中对象时物理自愈注册等变化也能刷新）
  - **GameObject 对象属性**：组件页顶部 Unity 式 `[启用 ✓][名称]` 行 + Tag 编辑行（均入撤销栈、每帧回读、随场景保存）；场景树失活对象灰显（含父链级联态）
  - **引擎 active 语义**：`GameObject::isActive()`（自身）/ `isActiveInHierarchy()`（父链级联，Unity 语义：父失活子随失活）/ `setActive()`；失活对象不渲染（RenderSystem）、不更新行为（BehaviorSystem，重新激活后 onStart 补跑）、UI 不参与绘制/射线/按钮（UIRenderSystem 一处过滤三处生效）、物理刚体移出模拟（`b2Body_Enable/Disable`，仅状态变化时调用）；失活对象上的相机不计入场景相机兜底判定
  - **tag 落盘**：对象级 `tag`/`active` 字段随 `.scene` 序列化（空标签/启用态不写入保持旧文件兼容，旧文件回退空 tag + 启用）
  - **资源面板文件类型图标**：`.scene` 蓝 SC / `.anim` 橙 ▶ / `.prefab` 青 PB / `.sprite` 紫 SP / `.wav` 绿 ♪ / `.ttf` 深灰 A 手绘彩色圆角图标（16/32/56 三档，树与网格共享同一模型一处生效）；私有后缀此前全落 OS 默认白板文件图标

- **精灵表功能（P38，编辑器）**：Unity 式图片精灵表定义与动画帧编辑——资源面板右键图片「定义为精灵表…」弹出网格配置对话框（行列/帧宽高/边距/间距，左侧纹理预览叠加网格线，自动推算），保存 `.sprite` 元数据文件；`.sprite` 双击打开精灵表视图 Dock（缩略图网格，点选帧后拖拽 → 自定义 MIME `application/x-sprite-frame`）；Animation 窗口接受精灵拖入，自动新建/追加帧到当前剪辑
- **编辑器易用性批次（P32~P36，编辑器 + 引擎）**：
  - **部署与日志（P32）**：`cmake --install` 后 SDK/安装目录自带 Qt DLL（windeployqt），本地双击 `Editor.exe` 即可运行；引擎文件日志可切换到任意目录，编辑器打开项目后日志写入项目 `.shitengine/log`（不再落在启动目录）；日志面板新增「保存日志…/清除」按钮（编辑器侧日志此前仅内存、崩溃即丢）
  - **失败反馈可感知（P33）**：构建失败弹窗显示真实原因（含 cmake 未安装在 PATH 的提示）；插件加载失败（DLL 缺失/ABI 不匹配）与热重载失败弹窗提示；导出前校验 SDK 运行库与脚本 DLL 完整性（缺则导出失败，不再产生"导出成功"的残缺包）；启动恢复上次项目失败弹窗说明；`.anim` 资产读取/解析失败弹窗提示
  - **查找导航（P34）**：场景树顶部名称过滤框（Ctrl+F 聚焦，匹配节点保留祖先链）；检查器组件/字段搜索框（按类型名/字段名/显示名过滤，清空恢复）
  - **资源管理（P35）**：资源面板树/网格右键菜单——刷新 / 新建文件夹 / 导入文件… / 重命名 / 删除（删除前确认）
  - **批量与入口（P36）**：场景树多选（Ctrl/Shift）时检查器进入批量编辑——公共组件字段编辑应用到全部选中对象（一次撤销；引用字段/只读字段不提供批量编辑）；命令行入口 `Editor.exe <xxx.scene>` / `--project <dir>`（支持 .scene 文件关联）
- **文件日志落盘（引擎）**：日志除控制台外同时写入当前项目 `.shitengine/log/log_YYYYMMDD_HHMMSS.txt`（按启动时间归档），每条日志即时 flush——进程崩溃时最后一段日志不再丢失，方便排查闪退
- **文件拖到属性面板自动填充（P31，编辑器）**：从资源面板或文件管理器把文件拖到检查器，按扩展名语义自动匹配选中对象的路径类 `std::string` 字段并填充（图片→texture/sprite/sheet，音频→audio/sound，字体→font，`.anim`→anim/clip，`.scene`/`.prefab`→scene/prefab；扩展名不在已知表且对象只有一个路径字段时兜底填充）；写入接入既有 dirty + 撤销栈，拖拽悬停虚线高亮提示，播放态只读锁拒绝

### 修复

- **选中唯一对象后属性面板卡在「系统属性」（高，编辑器）**：视口点空白取消选中时只清了检查器/瓦片/动画面板、不清场景树 current——再点树上仍是 current 的那行时 Qt `setCurrentIndex` 相等早退不发 `currentChanged`，`objectSelected` 永不发出，检查器卡死在未选中的系统面板，直到新建对象把 current 挪走才恢复。点空白现统一清空树选中 + Gizmo（新增 `SceneTree::clearSelection`，current 置无效经 `objectSelected(nullptr)` 走统一清空路径）；场景树补 `clicked` 兜底重发（点击已是 current 的行也必发 `objectSelected`，任何选中态失同步可点击自愈）；`newScene`/`openScenePath` 清场前先清检查器/视口选中态（对齐 `rollbackScene`，消除对象销毁到下一帧同步之间的悬垂指针窗口）
- **全库 BUG 批量修复（反射 / 序列化 / 引擎核心 / 编辑器，14 项）**：
  - **反射·属性注解挂错声明（严重）**：`SHIT_PROPERTY(isFlipped, setFlipped)` 与 getter 之间隔了注释，GNU 属性前向附着到 `onAfterDeserialize` 上，属性类型被扫成 `void`——此前靠生成器按属性名白名单硬猜才碰巧正确。注解已紧贴 getter；Scanner 改为按 getter 名查类内方法表解析真实返回类型（注解放错位置时兜底），类型为 void/引用时 WARN 并跳过（不再生成不可编译代码）；`SHIT_METHOD` 补齐 `paramTypes` 收集（此前恒空，带参方法一生成就编译失败），`TypeInfoBuilder::Method` 增加参数类型列表；字段/方法/属性三路 SHIT_META 提取统一为"仅 `({...})` 结构化语法"过滤（简单标记误入会拼出未声明标识符）
  - **属性不序列化（高）**：检查器可编辑的反射属性（SpriteRenderer 的 sourceRect X/Y/W/H、flipped）保存场景后丢失——`Prefab::Capture` 只遍历 fields。现已随 `properties` 段落盘并经 setter 恢复（撤销快照/复制粘贴同享）；`setSourceRectX/Y/W/H` 物化 nullopt 时按纹理尺寸兜底（此前 `{0,0,0,0}` 会让精灵 0×0 消失且无法回到整图），W/H getter 整图态返回实际纹理尺寸
  - **退出时插件卸载顺序颠倒（严重·UAF）**：Runtime 与编辑器预览 `stop()` 均先 `UnloadAll()` 再 `Game::Destroy()`——场景内插件 Behavior 组件析构的虚调用打到已解除映射的 DLL vtable（退出必崩）。已统一为"先销毁引擎再卸载插件"（与热重载路径同序）
  - **运行态切场景重复注入相机（高）**：`ensureDefaultCamera` 只扫 `m_gameObjects`，运行中加载场景时对象全在 pending 队列 → 文件里有相机也再补一个（双相机渲染两遍）。新增 `Scene::hasEnabledCamera()/findGameObjectByName()` 覆盖正式 + pending 容器
  - **SceneSerializer 系统 Color 字段越界读写（中高）**：`Color`（4×uint8_t）被按 `glm::vec4`（16 字节）读写——反序列化越界写 12 字节破坏相邻内存；int 兜底分支补 `size == 4` 校验（防 libclang 模板退化 "int" 按真实对象宽度误写）
  - **场景文件损坏时父子关系错位（中）**：`fromJson` 遇非法对象条目跳过不占位，后续所有对象的 `parent` 下标整体错位一格；非法条目现以 nullptr 占位并在层级重建时跳过
  - **`setScene` 级联迭代器失效隐患（中）**：子物体级联的 `onAttach` 可重入改 `m_children`；改为快照遍历 + 归属校验（AGENTS.md 约定）
  - **`Game::destroy()` 不复位暂停态（低）**：Destroy → 重新 Init 后引擎静默保持冻结
  - **Animation 窗口无法加帧（严重·编辑器精简过度删除）**：接收精灵帧拖入的 `dropEvent/addSpriteFrames` 与左侧面板一起被删，且无替代入口——新建剪辑后帧既加不进也删不掉。已恢复拖入接收端（缩略图按 .sprite 元数据 cols 切帧）+ 实现"双击时间轴块移除帧"（提示文案早已承诺）；窗口新增 `setProjectRoot` 解析项目相对纹理路径
  - **瓦片面板信号孤儿化（严重）**：视口瓦片画笔（`setPaintTileId/paintTileAt/网格线/PaintTiles 拖拽`）被删而 TilesetDock 原样保留——点选瓦片/橡皮完全无效。已恢复视口画笔与 `tileSelected → setPaintTileId` 接线
  - **拖精灵帧行列错位（高）**：落点精灵的列数按纹理宽度反推，与 .sprite 元数据 cols 不一致时拖 A 帧显示 B 帧；信号补传 `cols`（与精灵表缩略图、引擎 `getFrameRect` 同源），落点同时由"视口中心"改为真实鼠标位置
  - **只读属性行不刷新（中）**：回读 lambda 调 getter 后丢弃结果，标签冻结在构建时刻；现每帧刷新
  - **属性/字段编辑不入撤销栈（中）**：`valueChanged` 先写值后 `emit fieldEdited`——undo 的 before 快照已含首次改动，单步编辑 `before == after` 被丢弃；全部（属性 4 分支 + 字段 7 分支 + 系统面板 8 分支）改为先 begin 再写
- **项目插件 DLL 加载失败 126（引擎命名，高）**：插件按模块名静态导入引擎 DLL，而 Debug 构建的引擎带 `-d` 后缀（`ShitEngine-d.dll`）、MinGW 构建带 `lib` 前缀——用 Debug 编辑器加载 SDK 构建的插件时名字对不上，Windows 找不到 `ShitEngine.dll` 模块报 126（往项目 bin/ 拷引擎 DLL 无效：默认搜索路径不含插件所在目录，且重复加载会分裂引擎静态状态）。引擎 DLL 现已全配置统一命名 `ShitEngine.dll`，插件导入名恒与宿主进程内引擎模块一致，加载器直接复用内存实例；`PluginManager` 同时改用 `LoadLibraryExW`（`LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS`，支持解析插件自带依赖、宽字符路径）并在 126 错误信息中给出原因提示
- **`forEachComponent` 迭代器失效（高）**：`onAttach`/`onStart` 等回调内 `removeComponent` 修改组件 map 会使实时遍历的迭代器失效（`System::init` 补扫等路径）；改为快照遍历 + 回调前归属重验
- **`createGameObject` 挂在场景时序不一致（中）**：与已修复的 `addGameObject` 不同，`createGameObject` 先 `setScene` 后入容器，`onAttach` 触发时对象尚不在 `m_gameObjects`，运行态下组件挂载时 `m_scene` 为 null 不注册不索引；已统一为「先入容器再 setScene」
- **`processPendingRemoveSystems` 悬垂引用（低）**：`destroy()` 回调内 `unregisterSystem` 追加条目使 vector 重分配后，循环持有的 `const auto&` 引用悬垂；改为按值拷贝
- **`m_viewportRatio` 反射类型名错误**：libclang 解析退化 `int`，修正为 `SDL_FRect`

---

## [1.4.1] - 2026-08-16

### 修复

- **编辑器 Gizmo 拖拽不更新 Box2D 刚体位置**：移动/旋转带 `RigidBody2D` 的对象时，只改了 `TransformComponent`，没有同步 Box2D 刚体——`Static` 刚体（如地面）的碰撞箱显示与实际物理碰撞位置永久错位；已修复为 Gizmo 拖拽后同步调 `RigidBody2D::setTransform`

---

## [1.4.0] - 2026-08-14

> 🎉 **编辑器驱动 + 资产化工作流**。从 v1.3.0 的"引擎可运行"升级到"编辑器做所有事"：场景系统可视化、动画资产化、场景管理统一化、跨平台 CI 构建。

### 新增

- **场景系统面板（P30，引擎 + 编辑器）**：Unity 风格——检查器未选中对象时显示「场景系统」面板，可添加/移除系统（含插件自定义系统，反射收集），编辑系统优先级，修改系统反射字段（如 `PhysicsSystem2D` 的 `Gravity`、`Pixels Per Meter`，即时生效）：
  - 引擎侧：`System` 基类加入 `SHIT_REFLECT(WhiteList)` 反射链（`onFieldChanged` 虚函数）；`PhysicsSystem2D` 暴露 `m_gravity`/`m_pixelsPerMeter` 反射字段；`Scene` 新增按类型名注册/查询/移除/枚举系统 API
  - `.scene` 序列化：`"systems": [{"type": "PhysicsSystem2D", "fields": {...}}]` 数组落盘，排除默认三系统（BehaviorSystem/RenderSystem/UIRenderSystem），旧文件无此字段向后兼容
  - 热重载保护：卸载 DLL 前 `flushPendingSystemRemovals` 清理插件系统，防止 vtable 悬垂
- **场景管理统一化**：`Scene` 标记 `final`（不再支持继承），`LoadSceneFromFile` 为加载场景的唯一公开入口；Runtime 空场景兜底改用临时文件 + `LoadSceneFromFile`，编辑器预览场景改用 `QTemporaryFile` + `LoadSceneFromFile`
- **动画资产化（Unity 风格）**：
  - AnimatorDock 只允许 `.anim` 文件——移除内嵌剪辑编辑（纹理/网格/帧序列点选/时长/循环），每个状态**必须**引用 `.anim` 资产
  - Animator 运行时只使用 `.anim` 文件——`stateToJson` 移除 `clip` 序列化（只写 `assetPath`），`parseData` 从 `.anim` 文件加载剪辑到运行时缓存；旧场景含内嵌 clip 的状态向后兼容
- **CI 跨平台构建**：GitHub Actions 三平台工作流——Windows（MSVC + VS2022，BUILD_TOOLS=OFF）、Linux（GCC + Ninja，BUILD_TOOLS=ON，含编辑器）、macOS（Clang + Ninja，BUILD_TOOLS=ON，含编辑器），每平台 `cmake --install` 打包 SDK 上传 artifact
- **动画剪辑 + Animator 状态机（P28，引擎 + 编辑器）**：精灵动画从"运行时动态播放"升级为"可序列化、参数驱动的状态机"：
  - **引擎**：新增独立目录 `Animation/` —— `AnimationClip`（剪辑名/纹理路径/网格参数/每帧时长/循环/默认/帧序列，JSON 可序列化，可作 `.anim` 资产）与 `Animator`（**状态机组件**：状态集 + 转换 + 参数 float/bool/trigger；`setFloat`/`setBool`/`setTrigger` 参数驱动；BehaviorSystem 驱动 `onUpdate`——推进当前状态剪辑 + 求值转换，满足条件即切状态并重启动画）。`AnimationComponent`（可序列化多剪辑版）保留，`AnimationClip` 从其中迁至 `Animation/AnimationClip.h`
  - **序列化**：`Animator` 以反射字符串载体 `m_animatorData`（JSON：states/params/transitions）随 `.scene` 落盘，`onAfterDeserialize`/`onFieldChanged` 解析重建；`syncData()` 反向同步
  - **状态机 API**：`addState/setState/removeState`（首状态自动为入口）、`addParam/setParam/removeParam`、`addTransition/setTransition/removeTransition`（from=-1 任意状态）、`currentStateIndex/evaluateTransitions`；删当前状态自动停播、删参数连带清理引用它的转换条件、trigger 求值后自动消耗
  - **编辑器**：检查器为 Animator 渲染**专用状态机编辑器**（`animatorwidget`）——参数表（类型/名/值增删）、状态列表（入口标记）+ 选中状态剪辑编辑（纹理/网格/时长/循环/**帧序列点选**）、转换编辑（from→to + 条件增删）；AnimationComponent 仍渲染剪辑编辑器；均写回载体并接撤销 + dirty
  - **Unity 风格 Animator 窗口**（`animatordock` + `animatorgraphview`，独立右侧 Dock「窗口→Animator」）：QGraphicsView 可视化状态机图——状态方块节点（入口状态黄色标记）、转换箭头曲线、**右键从一个状态拖到另一个状态创建转换**（空白处引出=任意状态）、**拖节点移动**（坐标随 `.scene` 保存）、滚轮缩放、Delete 删除选中状态/转换；左侧参数面板（float/bool/trigger 增删与值）、底部选中状态/转换属性（剪辑编辑 + 帧序列点选 / from-to + 条件）；`AnimatorState` 新增 `graphX/graphY` 图坐标字段随载体序列化
  - **`.anim` 资产**：资源面板过滤 `.anim`，双击 → 解析 `AnimationClip` JSON 应用到选中对象 Animator 的当前状态（`onAnimOpenRequested`）
  - **示例**：`Examples/scenes/AnimatorTest.scene`（idle/run/jump 三状态 + speed/grounded/jump 三参数 + 4 条转换）+ `Examples/resource/run.anim` + `PlayerAnimatorController` 行为脚本（A/D→speed、Space→jump trigger 驱动切换）
- **Tilemap 瓦片地图（P27，引擎 + 编辑器）**：2D 关卡搭建落地——新增 `Tilemap` 组件（继承 RendererComponent），把瓦片集纹理（sprite sheet）按 `m_gridWidth×m_gridHeight` 网格铺排成地图：
  - **引擎**：`Tilemap` 组件反射字段（Texture/TileWidth/TileHeight/GridWidth/GridHeight/TileWorldSize）；瓦片 id（-1 空格 / ≥0 索引）映射到纹理源矩形；`onRender` 按相机裁剪 + 视野粗剔除绘制每格；网格数据以反射字符串 `m_gridData`（逗号分隔含尺寸头）持久化，运行时 `m_tiles`（vector<int>）高效存储，`onAfterDeserialize`/`onFieldChanged` 双向同步
  - **API**：`setTexturePath`/`setTileSize`/`setGridSize`/`setTile`/`getTile`/`clear`/`getTileCount` 等；修改自动同步 `m_gridData` 保证 `.scene` 往返不丢
  - **编辑器**：组件自动出现在「Add Component」菜单与检查器；选中含 Tilemap 的对象时视口绘制**半透明青色网格线**（辅助对齐）；**瓦片刷图**——左键+Shift 放置画笔瓦片、右键擦除，拖拽连续刷，接入撤销栈（一次拖拽一步撤销，快照型）
  - **序列化**：`m_gridData` 按 std::string 原生序列化，场景加载/撤销恢复经 `onAfterDeserialize` 重建网格
  - **瓦片选择面板（P27 增强，编辑器）**：新增「瓦片」Dock（底部标签组第三页）——选中含 Tilemap 的对象时读取其瓦片集纹理，按 `tileWidth × tileHeight` 切成网格缩略图显示，点击选中该瓦片 id 作为画笔（再点同一格取消），顶部「橡皮」按钮切到擦除模式（-1）；画笔经 `Viewport::setPaintTileId` 注入视口，视口左键+Shift 即可刷**任意瓦片**（原固定 id=0），默认未选不刷（-2）防误刷；无 Tilemap 选中时面板显示占位提示，对象销毁/场景重建自动清空
- **物理关节（P26，引擎 + 编辑器）**：Box2D 约束玩法落地——新增 `Joint2D` 组件 + `JointType` 反射枚举（Distance 距离/Revolute 铰链/Weld 焊接/Prismatic 滑动），挂在本对象刚体（bodyA）与 `connectedBody` 引用字段指定的另一刚体（bodyB）之间：
  - **引擎**：`Joint2D` 组件带反射字段（类型/锚点/各关节参数），`ComponentRef<RigidBody2D>` 引用字段（检查器可拖拽、序列化存 UUID、目标销毁自动失效）；`PhysicsSystem2D` 认领组件创建/销毁 Box2D 关节（`b2Create*Joint`），目标刚体未就绪时每帧补建（自愈，同刚体语义）；世界锚点换算两刚体本地锚点；字段改动/类型切换经 `rebuildJoint` 销毁重建；场景/世界销毁时重置关节标志防悬垂
  - **参数**：Distance（Length/Spring/Hertz/Damping）、Revolute（Motor/角度限位）、Prismatic（AxisAngle/滑动限位/MotorForce）、Weld（刚性）；`onFieldChanged` 统一重建
  - **编辑器**：组件自动出现在「Add Component」菜单与检查器（Type 下拉、Connected Body 拖拽引用、Anchor 与参数输入）；视口物理调试新增**关节可视化**（青色虚线连接线 + 锚点圆点，复用「碰撞体」开关）
  - **序列化**：枚举按 int32、引用按 UUID、锚点按 Vector2 由 Prefab 序列化原生支持，`.scene` 可完整保存/加载关节
- **碰撞体编辑手柄（P25，编辑器）**：视口内直接编辑碰撞体形状——选中含碰撞体的对象时（「碰撞体」开关开启），其轮廓黄色高亮并叠加白色手柄：Box 四角方块拖拽改尺寸（屏幕位移逆旋转到对象局部系，双边伸缩；Ctrl 4px 吸附，最小 2px）、Circle 右端方块拖拽改半径（拖到鼠标处，Ctrl 吸附）；经 `setSize/setRadius` 写入并即时同步 Box2D 形状，拖拽接入撤销栈与 dirty 标记（复用 Gizmo 信号）。与「碰撞体」开关联动（轮廓隐藏时手柄一并失活）
- **Prefab 预置资产（P25，引擎 + 编辑器）**：Unity 式资产化——场景树右键「存为预置…」把选中对象**含子树**存为 `.prefab` 文件（新增 `SceneSerializer::toJson(GameObject*)`：子树 DFS 父先于子，与 .scene 同构）；资源面板白名单加入 `.prefab`（双击或拖入视口 → `SceneSerializer::fromJson` 追加实例化，根对象重名自动去重后缀、拖入落点映射为根对象世界坐标、自动选中）；引擎侧零格式改动（复用场景加载器），入撤销栈 + dirty
- **场景树多选 + 批量删除（P25，编辑器）**：`ExtendedSelection`（Ctrl/Shift 点选）；新增 `selectedObjects()`；Del / 右键「删除对象 (N)」批量删除——快照收集后逐个 `removeGameObject`（不迭代中删除），`scene_camera` 混选时过滤并红字提示、其余照删；撤销与 dirty 一次记录整批
- **播放态调试（P25，编辑器）**：播放中检查器**只读**（Unity 语义）——`Inspector::setPlayMode` 统一递归禁用表单（字段控件 / Add Component / 移除按钮 / 对象名栏 / 引用控件），但每帧回读刷新照常（运行时值实时可见）；视口 Gizmo 与碰撞体手柄拖拽禁用（`Viewport::setEditEnabled`，拾取仍可用）；进入/退出播放自动切换

- **跨分辨率恢复窗口越界（P25e，编辑器）**：保存的窗口几何来自更大屏幕/更高 DPI 时，恢复后右侧「属性」/底部「资源 日志」Dock 被推到屏幕外不可见（此前误判为面板丢失，清注册表无效——Dock 一直都在，只是被推出屏）。修复：`restoreGeometry` 异步生效后（延迟 120ms）按可用屏幕**正溢出**判定（宽/高超出或左/上越界，容忍 -8 阴影边距）钳制窗口尺寸并居中；普通小窗口/多屏布局不受影响

- **复制/粘贴对象（P24，编辑器）**：「编辑 → 复制对象 / 粘贴对象」（Ctrl+C / Ctrl+V）：复制把选中对象经 `Prefab::Capture` 序列化为 JSON 存入编辑器内部剪贴板（不占系统剪贴板，避免与文本复制冲突），粘贴经 `Prefab::FromJson` + `instantiate` 实例化——组件（含 UUID/引用字段）完整保留、重名自动追加「 (1)（2）」去重、父级继承，粘贴后自动选中新对象；输入框/文本框聚焦时快捷键不劫持（场景搜索/重命名输入照常）
- **检查器完善（P24，编辑器）**：属性面板两处增强——**对象名编辑**：面板顶部新增对象名输入框（选中对象即回显，回车/失焦提交）；**移除组件**：组件标题栏右侧新增「✕」按钮（hover 红色提示），点击经引擎新增的非模板 API `GameObject::removeComponent(std::type_index)` 移除并重建面板（模板版 `removeComponent<T>()` 重构为转调它）。两项均接入撤销栈（撤销标签「移除组件」/「重命名」）与 dirty 标记；护栏：`TransformComponent` 是对象基础组件拒删、`scene_camera` 的相机组件是编辑器视口基础设施拒删（违规仅日志红字提示，不崩溃）
- **快捷创建菜单（P24，编辑器）**：场景树右键菜单新增「新建」子菜单，五个模板——空对象 / 精灵 / 相机 / UI Canvas / 文本：各模板自动挂载对应组件（精灵 = SpriteRenderer、相机 = CameraComponent、Canvas = UICanvas、文本 = UIText）；「文本」优先挂到场景已有 Canvas 下，无 Canvas 时顺带自动创建一个（Unity 式 UI 层级适配）；对象名自动去重，入撤销栈 + dirty 标记

- **属性检查器 Add Component（P23，编辑器）**：Unity 式"添加组件"入口——检查器组件列表底部新增虚线「Add Component」按钮，点击弹出组件类型菜单；场景树右键「添加组件」菜单重构为两处共用的工具头 `componentmenu.h`（`collectAddableComponentTypes` / `buildAddComponentMenu`），行为完全一致。新增特性：**已持有的组件类型置灰并标注「（已有）」**（替代原先重复添加被 `addComponentInstance` 静默丢弃的不明确行为）；添加走反射工厂 + `addComponentInstance`，检查器立即重建显示新组件，接入既有撤销栈（撤销标签「添加组件」/ Ctrl+Z 恢复）与 dirty 标记（编辑会话安全）

- **窗口布局重排（P21，编辑器）**：改 `createDocks()` 让「场景视口 / 运行视口」改为窗口中央的标签页叠放（`QTabWidget`，`scene_camera` / 游戏相机语义与之前一致），「资源 / 日志」在窗口底部标签页合并（`tabifyDockWidget`，拖标题栏可拆回独立 Dock）；左侧场景树、右侧属性检查器保留。布局持久化升级为**带版本号**（`QSettings::saveState(QMainWindow::SaveFullState, kLayoutVersion)` / `restoreState(…, kLayoutVersion)`），旧版布局不匹配时自动落回默认排列，重启不失真

- **「窗口」菜单（编辑器）**：菜单栏新增「窗口」，列出全部可停靠面板（场景 / 属性 / 资源 / 日志），勾选 = 显示——面板右上角关闭后可从菜单重新打开；复用 `QDockWidget::toggleViewAction()`，勾选状态与面板可见性自动同步，关面板/恢复布局后菜单状态不失真

- **组件 UUID + 组件引用字段（P20，引擎 + 扫描器 + 编辑器 + 示例）**：Unity 式"组件拖拽引用"基础设施——
  - **组件持久 UUID**：`Component` 基类新增 64 位随机 ID（`getUuid()/setUuid()`，`GenerateComponentUuid()`，0 保留为空引用），构造即分配；随 `.scene` 落盘（`Prefab::ComponentData.uuid`）——ID 跨编辑会话稳定；旧 `.scene` 无 `uuid` 字段时加载现场分配，向后兼容
  - **`ComponentRef<T>` 引用字段**（`GameObject/ComponentRef.h`）：字段内只存目标组件 UUID（8 字节），`get()/operator->/operator bool` 经当前场景索引懒解析；目标组件被移除/对象销毁后自动返回 nullptr——**永不悬垂**（与 `WeakComponentRef` 会话期弱引用互补：它是可序列化的持久引用）。运行时实例化（`Prefab::instantiate`）不恢复记录 ID，防复制实例共享 uuid 引用串线
  - **Scene UUID 索引**：`Scene::componentByUuid()` 公开查询 + 索引随组件生命周期维护（`registerComponent/unregisterComponent`、`GameObject` 挂载/卸下/清理全挂钩，覆盖不主动注册系统的组件如 TransformComponent）；随机 uuid 撞车自动重发并告警
  - **反射与序列化支持**：扫描器识别 `ComponentRef<具体组件类型>` 字段（剥 `Shit::` 前缀解析模板参数），生成 `.Ref("<目标类型>")` 链式标记；`FieldInfo::refType` 标识引用字段（`isReference()`）；Prefab 序列化按 8 字节 UUID 直读直写（0 = 空引用）
  - **检查器拖拽引用（编辑器）**：组件标题栏可拖拽（`ComponentHeaderLabel`，携带 UUID/类型名）；引用字段渲染为引用控件 `RefFieldWidget`（显示「对象名 (组件类型)」+「✕」清除按钮），接受组件头拖拽与**场景树对象拖入**（自动挑选第一个类型可赋值的组件；类型校验沿反射基类链做与运行期 dynamic_cast 同语义的判定）；编辑走既有 dirty 标记 + 撤销快照
  - 示例 `CoinDemo.h` 的计数文本改由 `ComponentRef<UIText>` 引用（检查器拖拽/序列化恢复，不再按名现查），`CoinCollect.scene` 各组件带 uuid 落盘验证全链路

### 修复

- **脚本工程构建配置随 SDK 引擎 DLL 形态（编辑器，工程收尾）**：`ScriptBuilder` 此前固定 `--config Debug`（MSVC）/ `-DCMAKE_BUILD_TYPE=Debug`（MinGW）——SDK 只含 Release 引擎（`ShitEngine.dll`，无 `-d`）时，Debug 插件与 Release 引擎跨 DLL 传 `std::string`（`_ITERATOR_DEBUG_LEVEL` 不一致）在 `RegisterPluginTypes` 阶段崩溃，即「MyGame 插件加载失败」根因。修复：`sdkBuildConfig()` 按 SDK bin/ 的引擎 DLL 形态探测（只有 `ShitEngine-d.dll` → Debug，否则 Release），MSVC 与 MinGW 分支统一套用；Debug SDK（仅 `-d`）行为不变
- **SDK 安装漏带第三方编解码 DLL（引擎）**：Engine install 清单只含 SDL3 四个 DLL，SDL_mixer/image 动态加载的编解码器（mpg123/vorbis/ogg/opus/FLAC/png/webp/tiff/xmp/wavpack/gme）不随 SDK 分发——独立 Runtime / 导出包运行缺 DLL 崩溃。修复：改为 `install(DIRECTORY bin/ … FILES_MATCHING *.dll)`（排除示例插件），SDK 自包含，且不再硬编码 MSVC/MinGW 前缀命名差异
- **编辑器反复闪退修复（P22，编辑器）**：定位到确定性崩溃——`EnginePreview::refreshCameras()` 的"上一帧游戏相机延续"逻辑先解引用后校验：`m_gameCam` 是跨帧缓存，播放中游戏逻辑销毁相机或切换场景（旧场景整体销毁）后即为悬垂指针，下一帧 tick 里 `prev->getOwner()->getName() != "scene_camera"`（`preview.cpp`）读取已释放内存（调试堆 0xDD 填充），`std::string::_Equal` 内访问 `0xffffffffffffffff` 触发访问违例——七份崩溃转储（14:24/14:25/21:38/21:39/21:40，`Editor.exe!EnginePreview::refreshCameras+0x13b` ← `tick+0x82`）栈完全一致。修复：延续前先用指针比对遍历当前场景确认相机仍存活（不触碰悬垂内存），通过后才解引用——场景切换/对象销毁后自动落回重新挑选，不再崩溃
- **示例 Player 控制器反射化（示例）**：`Examples/src/Player.h` 是 P6 迁移前的遗留类，未加 `SHIT_REFLECT` 宏——扫描器不登记，检查器加不了、`.scene` 序列化不了（组件在编辑器里"不存在"）。补齐反射标记与 `speed` 字段元数据，Player 成为可编辑/可序列化的标准行为组件
- **项目设置保存丢失启动场景（P15 遗留，编辑器）**：设置对话框「启动场景」下拉只列 `<项目>/Scenes/` 目录下的 `.scene`——场景文件不在该目录（如放项目根目录）时下拉无匹配项，保存设置即 `setScenePath("")` **静默清除** config.json 的 `scene` 字段，下次启动项目退回空场景。修复：下拉追加「（当前）场景名」兜底项并默认选中——当前启动场景总能被保存
- **刚体暂缺 Transform 告警降噪（引擎）**：`.scene` 组件顺序不定导致的"缺少 TransformComponent"是自愈补建的正常瞬态，由 WARN 降为 DEBUG——每次场景加载不再刷 6 条告警（永久缺 Transform 的异常对象由补建循环静默跳过，不刷屏）
- **数据驱动场景物理系统丢失（P7 回归，引擎）**：P7 把示例从 C++ 搭建迁移为 `.scene` 数据驱动后，`PhysicsSystem2D` 从未被注册进场景（旧 `PhysicsTestScene.cpp` 的 `registerSystem<Shit::PhysicsSystem2D>()` 随搭建代码删除；`Scene::init` 只注册 Behavior/Render/UI 三系统）——Runtime 与编辑器的所有 `.scene` 场景**静默无物理**（刚体不落、重力无效）。修复（三层自愈，与引擎"补挂/补扫"机制一致）：
  - `RigidBody2D::onAttach` 未被任何系统认领时自动 `registerSystem<PhysicsSystem2D>()` 并重试认领——首个刚体挂载即拉起物理世界（Runtime / 编辑器实时加组件 / 撤销重做重建场景统一生效）
  - `onComponentAttached` 先注册进 `m_bodies` 再建体；`PhysicsSystem2D::update` 每帧补建"已注册但未建体"的刚体——`.scene` 组件顺序不定（Transform 在刚体之后反序列化）时不再永久丢失
  - 物理 API（`applyForce/applyImpulse/setLinearVelocity/setTransform/setBodyType`）调用前 `ensureBody()` 自愈建体——`onStart`（BehaviorSystem 先于物理系统执行）里调物理 API 不再静默落空
- **编辑器播放期悬垂指针崩溃（引擎 + 编辑器）**：播放中游戏逻辑销毁/新建对象（行为 `onUpdate` 里 `removeGameObject`、子弹回收、`LoadScene` 切关等）后，场景树行、视口 Gizmo、检查器仍持有已释放的 `GameObject*/Component*`，下一帧渲染/回读即 use-after-free 崩溃。修复：
  - 场景结构引入**代数（generation）**：任何对象增删/组件增删/改名/改父递增（`Scene::getGeneration/bumpGeneration`，`GameObject` 为友元）；新增 `Scene::containsGameObject` 供编辑器校验旧选中指针
  - 编辑器每帧 `onSceneFrameReady` 同步：场景指针或代数变化 → 重建场景树（不自动选中）→ 选中对象仍存活则恢复选中并重绑检查器/Gizmo，已被销毁则清空选中态；`SceneTree::setScene` 增加 `autoSelect` 参数、新增 `selectedObject()`
  - `EnginePreview::tick` 每帧跟随 `SceneManager::GetCurrentScene()`（播放切关后不再持有被销毁的旧场景）；相机被删后自愈补齐（`ensureCameras`），不再因 tick 提前 return 而冻结编辑器
  - `Viewport::drawGizmo` 二次防呆：选中对象不在场景则清除选中
  - 新增 `Game::SetIsRunning(bool)`：编辑器播放期间置真，使 `Scene` 增删走与 Runtime 一致的**延时路径**（帧末统一增删）——游戏逻辑在迭代中删除对象不再导致容器迭代器失效；停止播放复位
- **Scene 容器迭代安全（引擎）**：`update()` 销毁队列与 `destroy()` 全量清理改为"**先整体搬出容器再逐 clean**"；`processPendingAdditions` 先搬出再处理（`onAttach` 内再增删不进迭代容器）；`removeGameObject`/`removeGameObjectByName` 非运行分支**先摘除再 clean**——`onDetach/onDestroy` 回调内重入增删对象不再迭代器失效/双重清理
- **`GameObject::setScene` 组件遍历（引擎）**：`onAttach` 改为快照遍历 + 生命周期令牌守卫，回调内 `removeComponent`/销毁 owner 不再使 `unordered_map` 迭代器失效
- **音频句柄悬垂（引擎）**：`AudioPlayer::Play` 改为返回 `std::shared_ptr<AudioTrack>`（track 播完引擎只释放自己的引用，调用方持有的句柄不会悬垂）；`AudioTrack` 持 `AudioTrackGroup` 的 `shared_ptr` 令牌，组不会再先于 track 销毁（此前 `AudioPlayer::destroy` 释放组后，仍被外部持有的 track 析构会访问已释放内存）
- **删除相机导致编辑器冻结（编辑器）**：场景树拒绝删除 `scene_camera`/`game_camera`（相机是编辑/运行基础设施，删除后保存无法恢复）
- **项目设置保存旧 SDK 目录（编辑器）**：全局记忆 `lastSdkDir` 改为在 `applyToProject()` 之后取值——此前改 SDK 后「新建项目」向导仍预填旧路径
- **导出资源路径逃逸（编辑器）**：场景 JSON 中 `../` 形式的相对资源路径会写出导出包外且运行时落空——现按绝对路径分支处理（收进包内 `Assets/` 并改写字段），保证导出包自包含
- **日志面板颜色不生效（编辑器）**：`LogWidget::appendMessage` 不再以"选中行"方式上色（无效），改为把字符格式直接应用到插入文本——错误红/警告橙恢复可见
- **示例行为空指针（示例）**：`Player::onUpdate` 对未挂 `TransformComponent` 的对象安全跳过
- **播放中场景缺游戏相机导致双视口冻结（编辑器）**：`EnginePreview::tick` 此前在相机缺失时提前 return——播放态 `ensureCameras()` 补建的相机走引擎**延时添加**（`m_pendingAdditions`），要等 `SceneManager::Update()` 统一 flush 才进场景，提前 return 使补建永不生效（停止播放后滞留的 pending 相机与编辑态再建的相机还会叠加成两个 `game_camera`）。修复：不再提前 return，缺失的相机由各 pass 空守卫跳过、pass 间按名重新定位——补建相机在游戏 pass 的 update 中入场景后当帧生效，游戏逻辑销毁相机后下一帧自愈；顺带消除游戏 pass 内销毁相机后编辑 pass 仍解引用缓存指针的悬垂隐患

### 新增

- **碰撞回调（P19 玩法回路，引擎 + 示例）**：`Behavior` 新增 `onCollisionEnter/onCollisionStay/onCollisionExit(GameObject* other)` 虚方法，由 `PhysicsSystem2D` 在物理步进后按**接触对**驱动（Box2D Begin/End 接触事件 → 刚体对解析 → 定向派发给涉及对象上已启动的 Behavior）：
  - Enter/Stay/Exit 语义基于规范化刚体对集合（`a < b`）判定：新接触 → Enter；上一帧在集合、本帧仍在 → Stay（每帧一次）；结束 → Exit；接触重建/休眠唤醒不重复 Enter
  - 派发安全：回调前逐对校验刚体仍注册、对象仍在场景；`invokeCollisionCallbacks` 逐轮重扫（回调内销毁对象/移除组件不悬垂）；刚体/碰撞体销毁时同步清理接触集合（End 事件 shape 已失效无法自行解析，`destroyRigidBody`/碰撞体卸下兜底清除，防残留泄漏）
  - 碰撞体创建形状时开启 `enableContactEvents`（Box2D 默认关闭，否则无 Begin/End 事件）
  - 示例 `Examples/src/CoinDemo.h`：`BallDemo`（滚动小球打印接触对象）+ `CoinPickup`（金币被碰 → 音效 + 计数 + 销毁自己），配套演示场景 `Examples/scenes/CoinCollect.scene`
- **AudioSource 组件（P19，引擎）**：挂在对象上的音频播放组件（`Audio/AudioSource.h`，继承 Behavior）：反射字段 `AudioPath / Loop / Volume / PlayOnStart` 可序列化进 `.scene` 并由检查器编辑；`play()/stop()/pause()` 运行时控制，`onStart` 按 PlayOnStart 自动播放（全局暂停/编辑态不自动出声）；播放句柄持 `shared_ptr<AudioTrack>` 不悬垂
- **物理调试绘制（P19，编辑器）**：场景/运行视口按相机投影绘制碰撞体轮廓（动态绿 / 运动学黄 / 静态蓝灰 / 无刚体暗灰，随对象旋转），视口内工具条新增「碰撞体」开关（默认开启）——摆物理场景无需盲调
- **导出游戏（P18，引擎 + 编辑器）**：
  - 「文件 → 导出游戏…」：一键把项目装配为**绿色免安装游戏目录**（`<游戏名>.exe` + 引擎/SDL 运行库 + 项目脚本 DLL + 场景 + Assets + config.json），双击即玩
  - Runtime 硬化：`ShitRuntime` 启动时 chdir 到 exe 所在目录（Windows/POSIX）——导出包任意位置运行，不再依赖调用方 CWD；`Runtime/CMakeLists.txt` 新增 install 规则，SDK 自此携带 `ShitRuntime.exe`（导出从 SDK bin/ 取运行库，与仓库解耦）
  - 场景资源路径改写：导出时深度遍历场景 JSON，绝对路径资源复制进包并改写为 `Assets/…` 相对路径；项目根内相对路径按同相对位置带出——解决编辑器拖入资源存绝对路径导致运行包缺图的问题
  - 导出 config.json 自动生成（scene / plugins / inputMappings），输入映射随包带走（引擎本就合并读取 config.json）
- **打开代码编辑器（P16，编辑器）**：
  - 「编辑 → 打开代码…」（`Ctrl+Shift+O`）：用项目设置中配置的 IDE 打开项目根目录
  - IDE 在「文件 → 项目设置… → 通用 → 代码编辑器」下拉中选择：自动探测本机已安装的 Visual Studio Code / Visual Studio（vswhere 查询 + 常见路径回退）/ CLion（Toolbox 与传统安装）/ Qt Creator，也可「浏览…」手动指定任意 exe（存 `config.json` 的 `editor.ideExe`；未配置时菜单给出引导提示）
  - 新建项目（含脚本工程）模板补根 `CMakeLists.txt`（`project(name)` + `add_subdirectory(Scripts)`）：CLion / Visual Studio 打开项目根目录即得完整 CMake 工程；不影响现有构建流程
- **项目设置页（P15，引擎 + 编辑器）**：
  - 编辑器「文件 → 项目设置…」由单字段 SDK 输入框升级为设置对话框（`Editor/projectsettingsdialog.*`）：**通用页**（项目名称 / SDK 目录 / 启动场景下拉选择，写 config.json 的 `scene` 字段）+ **输入页**（动作与轴的按键映射编辑：点击键名按钮进入「按下任意键」捕获窗，支持多键与鼠标键、行内增删、重复键冲突警告后确认保存）
  - 输入映射持久化到项目 `config.json` 的 `inputMappings` 段（与引擎 `settings.json` 同构）；引擎 `Config::init()` 合并读取同目录 `config.json` 的 `inputMappings`（覆盖 settings.json）——独立 Runtime 与编辑器播放共用同一套按键映射；无 config.json 行为不变
  - 编辑器即时生效：打开项目 / 进入播放 / 保存设置时 `Config::loadFromJson` + `Input::InitMappings()` 热重编译（播放中改键立即生效）；新建项目模板默认附带映射（Jump=Space、Sprint=Left Shift、Horizontal=A/D、Vertical=S/W）
  - 键码工具收敛到 `Editor/keys.*`（Qt→SDL 映射自 `mainwindow` 迁出，显示名 / 转发名 / 存储名统一）
- **项目系统（P14，引擎 + 编辑器）**：
  - 编辑器「文件 → 新建项目…」向导（名称/位置/SDK 目录/脚本工程选项）与「打开项目…」（含最近项目列表、启动自动恢复上次项目）；项目配置 `config.json`（`engine.sdkDir` / `plugins` / `scene`，相对路径）
  - 项目私有状态迁移到 `<项目>/.shitengine/state.ini`（Qt IniFormat）：Dock 布局 / 窗口几何 / 最近场景随项目走，无项目回退全局注册表（`lastProjectDir`/`lastSdkDir`/`recentProjects` 仍全局）
  - C++ 脚本工程生成（`Editor/templates/`）：`Scripts/CMakeLists.txt`（`find_package(ShitEngine CONFIG)` + 反射扫描）与 `plugin_export.cpp`/`Behaviors.h` 骨架；「构建脚本」`Ctrl+B` → 异步 `cmake` 配置 + 编译（SDK 编译器自动探测：MSVC → VS 2022/2026 生成器候选逐个尝试，MinGW → Ninja），DLL 输出到项目 `bin/`
  - 热重载（`EnginePreview::reloadProjectPlugins`）：场景 JSON 快照 → 销毁对象（旧 DLL 代码析构完）→ 卸载插件 → 重载 DLL → 注册 → 快照恢复；编辑器现场不清空，Ctrl+B 循环开发无需重启
  - 修复构建覆盖失败（LNK1104-1 文件占用）：脚本工程产物输出到 `build/out/`，构建成功后 `reloadProjectPlugins` 先卸旧 DLL（释放文件锁）→ 回调替换 `bin/` → 再加载新 DLL；构建失败不影响已加载的旧插件
  - 修复移动 Gizmo 无法拖拽（P11 遗留）：`viewport` 的 Move 模式命中检测缺失（`DragMode::GizmoX/GizmoY` 从未赋值）——补 X/Y 轴手柄与中心方块整体拖（`DragMode::Move`）
  - 修复运行视图对象渲染双份：编辑器双 pass 渲染轮流改相机 `enabled`，保存恰好落在禁用态 → `game_camera` 被序列化为禁用 → 下次加载 `ensureDefaultCamera` 兜底新建重复相机 → 同画面渲染两遍。修复：tick 收尾把 `game_camera` 复位为启用；`SceneSerializer` 兜底时若存在同名 `game_camera` 相机则**启用复用**而非新建（旧文件自动自愈）
  - **运行态（Unity 式三态，引擎+编辑器）**：「▶ 运行」先编译脚本（项目含脚本工程且已配 SDK 时）并热加载，完成后进入播放；运行中可自由修改属性/场景（不记录撤销）；「⏸ 暂停/继续」仅冻结/恢复逻辑（画面保持）；「■ 停止」恢复**运行前快照**——运行期的对象/属性改动全部回退（保留编辑器相机）；**每次进入运行从头开始**：`Time::ResetTotalTime()`（时钟归零）、`BehaviorSystem::resetAllBehaviors()`（onStart 运行第一帧重新执行）、`Input::ResetState()`（键鼠快照清空，防卡键）；运行中触发换场景/新建/构建/切换项目/退出等会自动先停止（`openScenePath`/`openProjectPath`/`newScene`/`onBuildScripts` 单点防护）；关于对话框补充运行态说明
  - 引擎 `PluginManager`：config 中的相对 DLL 路径改为以 config.json **所在目录**为基准解析（编辑器 CWD 不可控；Runtime 同目录语义不受影响）
  - 引擎 SDK 完备：`cmake --install` 产物自包含（引擎/依赖 DLL、头文件、`ShitEngineConfig.cmake`、`ReflectionScanner.exe` + `libclang.dll` + libclang resource、`ShitEngineToolsConfig.cmake`）；`ReflectionScanSetup.cmake` 适配 SDK 模式（`REFLECTION_SCANNER_EXE`/`REFLECTION_CLANG_RESOURCE_DIR` 变量）；多配置生成器无 `CMAKE_BUILD_TYPE` 时按 bin/ 探测自动采用 `-d` 后缀
  - **产品化打磨（P13，纯编辑器）**：
  - 窗口图标（程序化生成）、`mainwindow.ui` 模板残留清理
  - `Del` 快捷键删除对象（树焦点生效、重命名编辑中豁免）；工具栏增补撤销/重做
  - Dock 布局持久化：退出自动记忆（`saveState`/`saveGeometry`），「视图 → 恢复默认布局」
  - 关于对话框更新（版本信息 + 全套快捷键表）
- **编辑操作增强（P11，引擎+编辑器）**：
  - 场景树：双击/F2 重命名、拖拽改层级（InternalMove，防环；`setParent` 即时生效并记入撤销）
  - Gizmo 三模式：移动/旋转/缩放（工具栏 + `Q/W/E` 快捷键）；旋转 15° 量子化（Ctrl 5°）、移动 Ctrl 10px 网格吸附、缩放 Ctrl 0.1 吸附
  - 拾取升级：精灵按 zIndex 取最上优先；无精灵时「变换点」拾取支持相机/空对象（编辑器相机除外）
- **播放器体验（P12，引擎+编辑器）**：
  - 引擎 `Input::SetMousePosition` — 编辑器播放态注入鼠标逻辑坐标（隐藏窗口下 SDL 轮询失效）
  - 引擎 `Log::SetMessageCallback` — spdlog 自定义 sink 转发 `ST_CORE_*`/`ST_*` 日志
  - 播放态运行视口 Qt 键鼠事件合成 `SDL_Event` → `Input::HandleEvent`（WASD/鼠标/滚轮可驱动游戏）
  - 日志面板实时滚动引擎日志（`[引擎]/[游戏]` 前缀 + warn/error 着色，跨线程 QueuedConnection）
- **撤销/重做（P9，纯编辑器）** — 场景级快照命令栈 `UndoStack`（`Editor/undostack.*`）：
  - 编辑手势事务化：Gizmo 拖拽（press→begin / release→commit）、检查器字段（首次变更 begin，`editingFinished`/按钮/下拉 commit）、场景树操作（操作前/后）→ before/after 全场景 `SceneSerializer` JSON 对比，无差异不入栈
  - 「编辑 → 撤销/重做」+ `Ctrl+Z` / `Ctrl+Shift+Z`；运行态（播放）不记录且禁用
  - 撤销/重做后整体重建场景并联动场景树/检查器/Gizmo；dirty 与「最后保存快照」对比——撤回到保存态时标题栏 `*` 自动消失
- **编辑器布局与默认场景（P9/P10 收尾）**：
  - 删除默认测试场景：启动即空场景（仅 `game_camera` + `scene_camera` 双相机），移除临时棋盘格贴图与 `PreviewMover` 行为
  - 场景树隐藏 `scene_camera`（编辑器相机不列入层级）
  - Dock 全独立：场景视口 / 运行视口 / 检查器均为独立 `QDockWidget`（可拖动、停靠、浮动，对齐 Unity 面板习惯），中央改空占位；资源面板移至底部与日志并排
- **资源浏览与创建管线（P10，纯编辑器）** — 新增 `Editor/assetsdock.*` 资源面板：
  - 目录树过滤 png/jpg/jpeg/bmp/wav/ttf/otf/scene，路径 `QSettings` 持久化，可编辑/浏览切换
  - 拖拽图片到场景视口 → 在光标世界坐标创建 `GameObject(Transform + SpriteRenderer(texturePath))` 精灵，自动选中并记入撤销
  - 双击资源面板 `.scene` → 带未保存提示打开
- **编辑会话安全（P8，纯编辑器）** — 不丢数据：
  - dirty 标记：Gizmo 拖拽结束 / 检查器字段变更 / 场景树操作 → 置脏，标题栏 `<场景名> *`
  - 关闭 / 新建 / 打开前未保存提示（保存 / 不保存 / 取消，保存失败或取消则中止）
  - 打开失败回滚：打开前全量 `SceneSerializer::toJson` 快照，`fromJson` 异常时清场并从快照整体恢复原场景
  - 最近场景：「文件 → 最近场景」子菜单（`QSettings` 持久化 5 条，自动剔除已删除文件）
  - 快捷键 `Ctrl+N/O/S`、`Ctrl+Shift+S` 与「场景另存为…」
- **场景数据驱动（P6）** — `.scene` 文件成为场景唯一来源（编辑 / 运行 / 切关共用）：
  - `SceneSerializer`（`Scene/SceneSerializer.h`）全场景序列化：对象 + 层级（v2 格式，`parent` 下标引用，兼容 v1 平铺）+ 组件（复用 Prefab）；加载后无相机自动补 `game_camera`
  - `SceneManager::LoadSceneFromFile(path)` — 从 .scene 文件加载 / 切换场景（启动、关卡切换统一入口）
  - `Component::onAfterDeserialize()` 反序列化钩子 — `Prefab::apply` 逐组件调用，用于重建「反射直写字段绕过的 setter 状态」
  - `SpriteRenderer` 新增反射字段 `texturePath` — 精灵纹理路径随 .scene 持久化，反序列化后自动重载（此前 `m_sprite` 只读、贴图丢失）
  - 编辑器存储/打开改用共享 `SceneSerializer`（替换手写 JSON），新增演示 `Runtime/Scenes/Preview.scene`

### 变更

- **游戏相机不定名（编辑器，对齐 Unity）** — 运行视口不再锁定名为 `game_camera` 的相机：引擎每帧从场景所有启用相机中自动挑选（priority 最小者优先，上一帧选择延续防抖动），`Main Camera`/`PlayerCam` 等任意命名均可；场景无任何相机时兜底编辑器相机 `scene_camera`，运行视口画面不断流。编辑器相机 `scene_camera` 仍为约定名（不入库、树中隐藏、拒绝删除）。新建场景模板不再预置 `game_camera`；旧场景残留的 `game_camera` 自动兼容为普通游戏相机（可自由删除，运行视图自动改选）
- **场景视图只渲染编辑器相机（编辑器）** — 编辑 pass 渲染期间暂时禁用其余全部相机（渲染后逐一恢复），多游戏相机分屏/画中画不再把各视口内容叠加进场景视图；运行视图 pass 仍渲染全部启用用户相机，多相机 viewport 分屏完整支持（引擎 `RenderSystem` 本就按 `viewportRatio` 逐相机渲染）
- **插件 ABI v2** — 移除 `CreateMainScene` 场景工厂导出，插件 = 脚本库（只导出身份 + `RegisterPluginTypes`），插件不再写场景搭建代码
- **Runtime 启动流程** — 读 `config.json` 顶层 `"scene"` 字段 → `SceneManager::LoadSceneFromFile`；缺省启动空场景、由序列化器兜底默认相机

### 新增

- **PluginManager 移入引擎共享（P7）** — `Engine/Plugin/PluginManager.h`，Runtime 与编辑器共用；编辑器启动时从 exe 同目录 `config.json` 加载插件，自定义行为类型可实例化 / 编辑 / 序列化
- **示例迁移为数据驱动（P7）** — PhysicsTest / UITest / InputMapping / ReflectionTest 由 C++ 搭建改为 `Examples/scenes/*.scene`：
  - 行为重构为 `SHIT_REFLECT` 脚本库（`Behaviors.h` / `ReflectionBehavior.h`）：指针引用改「对象名」字段在 onStart 解析；UIButton onClick 改 `ButtonClickDemo` 行为；物理重力改 `GravityConfig` 行为
  - 删除搭建代码与 `CreateMainScene`，Runtime 默认场景 `PhysicsTest.scene`
- **反射类型名归一化** — 插件全局类字段（`Shit::Vector2` 等）在 Prefab 序列化 / 检查器中按裸类型名分派（此前带命名空间前缀导致字段被跳过）
- **AudioTrack 补 SHIT_API** — 引擎外按值持有 EngineContext 时析构符号跨 DLL 可链接

## [1.3.0] - 2026-08-02

> 🎉 **首个正式 Release**。v1.1 / v1.2 为开发阶段里程碑，本次随 v1.3.0 一起发布。

### 新增

- **编译期反射系统** — libClang 解析 AST + 代码生成：
  - `SHIT_REFLECT` / `SHIT_META` / `SHIT_ENUM` 标记宏，`SHIT_REFLECT_BODY` 内嵌 friend 声明
  - `TypeRegistry` 运行时查询：类型名、字段偏移/大小、编辑器显示名、数值范围
  - WhiteList / BlackList 两种反射模式，支持多 `SHIT_META` 元数据
  - 成员指针路径（`memberOffset(&T::field)`）在运行时计算偏移，跨 ABI 自校验
- **UI 组件反射** — UITransform / UICanvas / UIImage / UIText / UIButton / UITextInput 全部接入反射元数据，为编辑器属性面板铺路
- **Prefab 数据驱动** — 反射克隆 + JSON 序列化，`Prefab::Build` 统一数据驱动接口
- **WeakComponentRef** — 组件弱引用，`GameObject` 销毁后引用自动悬空，杜绝 UAF
- **ST_CORE_ASSERT** — 错误处理契约第三层（assert 宏）
- **SDK 优先的消费模型** — 预编译 SDK + `find_package(ShitEngine)` 一行接入，移除 FetchContent 方式（README / 文档站同步更新）

### 重构

- **EngineContext 容器** — 抽离全部 12 个单例进 `EngineContext`，支持多实例（编辑器进程内预览 / 单元测试）
- **组件-系统解耦** — Scene 统一广播 `registerComponent` / `unregisterComponent`，System 通过动态识别接管组件
- **移除场景栈** — 改为 `LoadScene` 单一当前场景 + 全局暂停（对齐 Unity/Godot），`LoadScene` 延迟到更新结束后应用，避免 UAF
- **RenderSystem 收敛** — 渲染层统一走 `Renderer` 抽象 + 墓碑化遍历
- **Input 合并** — 键盘/鼠标三态 + 动作/轴映射统一为类 Unity/Godot API
- **物理像素比例** — `LengthUnitsPerMeter` 改为实例字段，`RigidBody2D::onAttach` 幂等创建碰撞形状

### 修复

- 全面代码审查确认的 **43 个 Bug**
- MSVC CI 构建失败 — 移除生成代码中的 ABI 相关 `static_assert`
- `SDL_Quit` 顺序、`TTF_Init` 布尔返回值判断、`Renderer` 静态方法空指针守卫
- `Game::Destroy` 空指针、`addComponent` 生命周期悬挂、场景切换悬垂
- 音频、事件、动画、UI 输入法、物理引擎等子系统残留问题
- 反射生成文件名命名空间化（`Shit__X.gen.h`），防跨命名空间冲突

## [1.2.0] - 开发里程碑

### 新增

- **UI 系统** — UITransform（锚点/枢轴布局）、UIImage、UIText、UIButton、UITextInput / UITextBox / UITextArea（含 IME 中文输入），UIRenderSystem 独立渲染管线
- **物理系统** — Box2D 3.1.1 封装：RigidBody2D / BoxCollider2D / CircleCollider2D，System priority=50，默认 32 像素/米
- **DLL 插件架构** — Runtime 动态加载插件 DLL，插件自带反射扫描与类型注册
- **FontManager** — 字体统一缓存管理

### 重构

- UI 子系统改用 ShitEngine 封装层（Renderer / KeyCode / Time / Color）
- pch.h 统一预编译头

## [1.1.0] - 开发里程碑

### 新增

- **核心架构** — Game / Scene / Component / System / GameObject 组件化架构，Behavior 脚本生命周期（onStart/onUpdate）
- **SDL3 渲染管线** — 逻辑分辨率 letterbox、最近邻缩放、像素对齐、多相机分屏、zIndex 排序
- **输入系统** — 键盘/鼠标 Down / Pressed / Released 三态检测
- **音频系统** — AudioPlayer 分层增益（master × group × track）、自动回收
- **配置系统** — `settings.json` JSON 配置，缺失时安全默认回退
- **资源管理** — 纹理/音频/字体懒加载与 RAII 回收，SpriteSheet 网格切割 + AnimationComponent 逐帧动画
- **事件总线** — 缓冲队列 EventBus，回调内可安全订阅/派发
- **结构化日志** — spdlog 多级日志，引擎/用户日志分离
- **Time** — DeltaTime / TotalTime / 帧率限制（SDL_AddTimer）
- **CI/CD** — GitHub Actions 四平台矩阵构建（Windows MinGW/MSVC、Linux、macOS）+ SDK 产物自动打包
