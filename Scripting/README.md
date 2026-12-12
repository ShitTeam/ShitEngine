# ShitEngine.Scripting（托管侧 SDK）

游戏脚本的 C# 编程接口。定位等价于 Unity 的 `UnityEngine.dll` / Godot 的 `GodotSharp.dll`。

**这不是引擎实现**，也不 host CLR。引擎通过将来的 C ABI（Phase 2）+
`ShitScriptHost.dll`（Phase 3.1）把本程序集加载进来，并注入四个后端的实现。

- 代码规范与全部命名决策理由：见 [CONVENTIONS.md](CONVENTIONS.md)
- 架构位置与路线图：见 [../ARCHITECTURE_ROADMAP.md](../ARCHITECTURE_ROADMAP.md) §4 / Phase 3

## 构建与测试

需要 .NET SDK 10.0+（本机已是 `10.0.301`）。

```powershell
# 构建
dotnet build Scripting/src/ShitEngine.Scripting/ShitEngine.Scripting.csproj

# 测试（109 个用例）
dotnet test Scripting/tests/ShitEngine.Scripting.Tests/ShitEngine.Scripting.Tests.csproj

# 只跑某一类
dotnet test Scripting/tests/ShitEngine.Scripting.Tests --filter "FullyQualifiedName~CrossLanguage"
```

`TreatWarningsAsErrors` 已开：构建通过即等于零警告。

C++ 侧不受影响，但提交前应确认：

```powershell
ctest --test-dir out/build/x64-debug --output-on-failure
```

## 现在能用什么

| 能力 | 状态 |
|------|------|
| `ScriptBehaviour` + 全部生命周期钩子（`OnStart`/`OnUpdate`/`OnFixedUpdate`/`OnCollision*`） | ✅ |
| `[Export]` / `[ScriptComponent]` / `[NativeComponent]` 特性 | ✅ |
| `[Export]` → `FieldKind` 映射 + `ExportScanner`（产出可直接填 `TypeInfo` 的描述数据） | ✅ |
| `GameObject` / `Component` / `Transform` / `ComponentRef<T>` 托管包装 | ✅ |
| `Scene` / `Time` / `Input` / `Debug` 门面 | ✅ |
| 异常隔离 + 连续失败熔断（`ScriptDispatcher`） | ✅ |
| `FieldKind` / `AssetType` / `KeyCode` 数值与 C++ 对齐（有测试钉住） | ✅ |
| 四个后端的 P/Invoke 实现（`IWorldBackend` 等） | ⬜ 等 Phase 2 的 C ABI |
| `ShitScriptHost.dll`（hostfxr + ALC + `ManagedComponent`） | ⬜ Phase 3.1 / 3.2 |
| 编辑器 `Ctrl+B` 编译 C#（`ScriptBuilder` 的 `dotnet` 分支） | ⬜ Phase 3.4 |

## 写给脚本作者的最小例子

```csharp
using ShitEngine;

namespace MyGame
{
    [ScriptComponent(DisplayName = "玩家")]
    public sealed class Player : ScriptBehaviour
    {
        [Export(DisplayName = "移动速度", Min = 0f, Max = 1000f, Step = 10f, Unit = "px/s")]
        public float Speed { get; set; } = 200.0f;

        private float _verticalSpeed;

        public override void OnStart()
        {
            Debug.LogInfo($"玩家就绪，速度 {Speed}");
        }

        public override void OnUpdate()
        {
            // 输入是「每渲染帧一次」的东西
            float horizontal = Input.GetAxis("Horizontal");
            Position += new Vector2(horizontal * Speed * Time.DeltaTime, 0f);
        }

        public override void OnFixedUpdate(float fixedDeltaTime)
        {
            // 按时间累积的量放固定步：帧率无关
            _verticalSpeed -= 980.0f * fixedDeltaTime;
            Position += new Vector2(0f, _verticalSpeed * fixedDeltaTime);
        }

        public override void OnCollisionEnter(GameObject other)
        {
            if (other.Tag == "Ground") _verticalSpeed = 0.0f;
        }
    }
}
```

## 目录结构

```
Scripting/
├── Directory.Build.props              编译选项（Nullable / TreatWarningsAsErrors / net10.0）
├── .editorconfig                      排版与命名规则（机器可执行）
├── CONVENTIONS.md                     代码规范与命名决策理由
├── README.md                          本文件
├── src/ShitEngine.Scripting/          SDK 程序集
│   ├── Math/                          Vector2 / Color / Rect（与 C++ 逐字节一致）
│   ├── Reflection/                    FieldKind / FieldValue / [Export] 扫描
│   ├── Runtime/                       包装类 + 门面 + 四个后端接口
│   └── Input/                         KeyCode / MouseButton
└── tests/ShitEngine.Scripting.Tests/  xunit
```

## 依赖

- 运行时：无第三方依赖（只有 BCL）。
- 测试：`Microsoft.NET.Test.Sdk` 17.11.1 / `xunit` 2.9.2 / `xunit.runner.visualstudio` 2.8.2
  —— 三者均已在离线 NuGet 缓存中；CI 需联网 restore（见 `build.yml` 的 `dotnet` job）。
