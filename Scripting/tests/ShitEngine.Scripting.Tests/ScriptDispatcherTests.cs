using System;
using ShitEngine.Reflection;
using Xunit;

namespace ShitEngine.Tests
{
    /// <summary>
    /// <see cref="ScriptDispatcher"/>：异常隔离与熔断。
    /// </summary>
    /// <remarks>
    /// 唯一的红线：<b>脚本异常绝不能穿透到引擎</b>（跨 P/Invoke 边界抛 = 进程崩溃）。
    /// 这几条用例就是那条红线的自动化版本。
    /// </remarks>
    public class ScriptDispatcherTests
    {
        [Fact]
        public void Invoke_Success_ReturnsTrue_ResetsFailureCount()
        {
            using var fixture = new FakeWorldFixture();
            var script = new TinyScript { ConsecutiveFailures = 2 };

            bool ok = ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate);

            Assert.True(ok);
            Assert.Equal(0, script.ConsecutiveFailures);
        }

        [Fact]
        public void Invoke_ThrowingScript_IsCaught_ReturnsFalse()
        {
            using var fixture = new FakeWorldFixture();
            var script = new ThrowingScript();

            bool ok = ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate);

            Assert.False(ok);
            Assert.Single(fixture.World.Logs);
            Assert.Equal(ScriptLogLevel.Error, fixture.World.Logs[0].Level);
            Assert.Contains("OnUpdate", fixture.World.Logs[0].Message, StringComparison.Ordinal);
            Assert.Contains("boom", fixture.World.Logs[0].Message, StringComparison.Ordinal);
        }

        [Fact]
        public void Invoke_SameScriptKeepsThrowing_IsDisabledAfterThreshold()
        {
            using var fixture = new FakeWorldFixture();
            var script = new ThrowingScript();

            for (int i = 0; i < ScriptDispatcher.MaxConsecutiveFailures; ++i)
            {
                Assert.False(ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate));
            }

            Assert.True(script.IsDisabledByHost);

            // 禁用后不再派发、也不再写日志（避免每帧刷屏——这正是熔断的目的）
            int logsBefore = fixture.World.Logs.Count;
            Assert.False(ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate));
            Assert.Equal(logsBefore, fixture.World.Logs.Count);
        }

        [Fact]
        public void Invoke_DisabledScript_IsSkipped()
        {
            using var fixture = new FakeWorldFixture();
            var script = new CountingScript { IsDisabledByHost = true };

            bool ok = ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate);

            Assert.False(ok);
            Assert.Equal(0, script.Count);
        }

        [Fact]
        public void Invoke_WithArgument_PassesArgument()
        {
            using var fixture = new FakeWorldFixture();
            var script = new ArgumentScript();

            bool ok = ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnCollisionEnter), 0.25f, script.OnFixedUpdate);

            Assert.True(ok);
            Assert.Equal(0.25f, script.LastDelta);
        }

        [Fact]
        public void Invoke_WithArgument_Throws_IsCaught()
        {
            using (var fixture = new FakeWorldFixture())
            {
                var script = new ThrowingArgumentScript();

                bool ok = ScriptDispatcher.Invoke(
                    script, nameof(ScriptBehaviour.OnFixedUpdate), 0.25f, script.OnFixedUpdate);

                Assert.False(ok);
                Assert.Single(fixture.World.Logs);
            }
        }

        [Fact]
        public void Invoke_NullScript_ReturnsFalse()
        {
            // 引擎侧句柄可能已失效，宿主拿到 null 脚本时不该崩
            Assert.False(ScriptDispatcher.Invoke(null!, "hook", () => { }));
        }

        [Fact]
        public void Invoke_NullAction_Throws()
        {
            var script = new TinyScript();
            Assert.Throws<ArgumentNullException>(() => ScriptDispatcher.Invoke(script, "hook", (Action)null!));
        }

        [Fact]
        public void Reset_ClearsDisabledState()
        {
            using var fixture = new FakeWorldFixture();
            var script = new ThrowingScript();

            for (int i = 0; i < ScriptDispatcher.MaxConsecutiveFailures; ++i)
            {
                ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate);
            }

            Assert.True(script.IsDisabledByHost);

            // 编辑器重新进入运行态时调用：改完 bug 点播放应该能重新跑
            ScriptDispatcher.Reset(script);
            Assert.False(script.IsDisabledByHost);
            Assert.Equal(0, script.ConsecutiveFailures);

            // 重置后仍会抛，但至少被重新派发了（日志条数增加）
            int logsBefore = fixture.World.Logs.Count;
            ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate);
            Assert.Equal(logsBefore + 1, fixture.World.Logs.Count);
        }

        [Fact]
        public void Reset_NullScript_NoOp()
        {
            ScriptDispatcher.Reset(null!);
        }

        [Fact]
        public void Invoke_DetachedHost_StillCatchesException()
        {
            // 宿主未挂载（初始化失败 / 单元测试）时也得捕获——此时只能退到 Trace
            ScriptHost.Detach();
            var script = new ThrowingScript();

            bool ok = ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate);

            Assert.False(ok);
            Assert.Equal(1, script.ConsecutiveFailures);
        }

        private sealed class TinyScript : ScriptBehaviour
        {
            public override void OnUpdate()
            {
            }
        }

        private sealed class ThrowingScript : ScriptBehaviour
        {
            public override void OnUpdate() => throw new InvalidOperationException("boom");
        }

        private sealed class CountingScript : ScriptBehaviour
        {
            public int Count { get; private set; }

            public override void OnUpdate() => Count++;
        }

        private sealed class ArgumentScript : ScriptBehaviour
        {
            public float LastDelta { get; private set; }

            public override void OnFixedUpdate(float fixedDeltaTime) => LastDelta = fixedDeltaTime;
        }

        private sealed class ThrowingArgumentScript : ScriptBehaviour
        {
            public override void OnFixedUpdate(float fixedDeltaTime) =>
                throw new InvalidOperationException("bad " + fixedDeltaTime);
        }
    }

    /// <summary>门面访问：对象 / 组件 / 变换 / 场景 / 时间 / 输入 / 日志。</summary>
    public class RuntimeFacadeTests
    {
        [Fact]
        public void GameObject_ReadsNameTagActive()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = fixture.World.CreateObject("Hero");

            Assert.True(go.IsValid);
            Assert.Equal("Hero", go.Name);

            go.Name = "Renamed";
            Assert.Equal("Renamed", go.Name);

            go.Tag = "Player";
            Assert.Equal("Player", go.Tag);

            Assert.True(go.IsActive);
            go.IsActive = false;
            Assert.False(go.IsActive);
            Assert.False(go.IsActiveInHierarchy);
        }

        [Fact]
        public void GameObject_AfterDestroy_BecomesInvalid_AndSettersAreNoOps()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = fixture.World.CreateObject("Hero");

            go.Destroy();

            Assert.False(go.IsValid);
            Assert.Equal("", go.Name);
            Assert.False(go.IsActive);

            // setter 不抛、不崩——这是「永不悬垂」的另一半
            go.Name = "x";
            go.Tag = "y";
            go.Position = new Vector2(1f, 1f);
            Assert.Equal("", go.Name);
        }

        [Fact]
        public void GameObject_NullObject_IsNotValid()
        {
            using var fixture = new FakeWorldFixture();

            Assert.False(GameObject.None.IsValid);
            Assert.Equal("", GameObject.None.Name);
            Assert.False(GameObject.None.IsActive);
        }

        [Fact]
        public void GameObject_Equality_ByHandle()
        {
            using var fixture = new FakeWorldFixture();
            GameObject a = fixture.World.CreateObject("A");

            var same = new GameObject(a.Handle);
            Assert.Equal(a, same);
            Assert.True(a == same);
            Assert.Equal(a.GetHashCode(), same.GetHashCode());
            Assert.False(a == GameObject.None);
            Assert.True(a != GameObject.None);
        }

        [Fact]
        public void GameObject_Transform_IsAutoCreated()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = fixture.World.CreateObject("Hero");

            Transform transform = go.Transform;
            Assert.NotNull(transform);
            Assert.True(transform.IsValid);

            transform.Position = new Vector2(10f, 20f);
            Assert.Equal(new Vector2(10f, 20f), go.Position);
            Assert.Equal(new Vector2(10f, 20f), transform.Position);
        }

        [Fact]
        public void GameObject_PositionForwardsToTransform()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = fixture.World.CreateObject("Hero");

            go.Position = new Vector2(3f, 4f);
            go.Scale = new Vector2(2f, 2f);
            go.Rotation = 45f;

            Assert.Equal(new Vector2(3f, 4f), go.Transform.Position);
            Assert.Equal(new Vector2(2f, 2f), go.Transform.Scale);
            Assert.Equal(45f, go.Transform.Rotation);
        }

        [Fact]
        public void GameObject_AddAndRemoveComponent()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = fixture.World.CreateObject("Hero");

            Assert.False(go.HasComponent<UiTextWrapper>());

            UiTextWrapper? added = go.AddComponent<UiTextWrapper>();
            Assert.NotNull(added);
            Assert.True(added!.IsValid);
            Assert.True(go.HasComponent<UiTextWrapper>());

            // 每种组件只有一个实例：再加返回同一个
            UiTextWrapper? again = go.AddComponent<UiTextWrapper>();
            Assert.Equal(added.Uuid, again!.Uuid);

            Assert.True(go.RemoveComponent<UiTextWrapper>());
            Assert.False(go.HasComponent<UiTextWrapper>());
            Assert.False(added.IsValid);
        }

        [Fact]
        public void Component_ResolveByUuid_BecomesNullAfterRemoval()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = fixture.World.CreateObject("Hero");
            UiTextWrapper added = go.AddComponent<UiTextWrapper>()!;

            ComponentRef<UiTextWrapper> reference = ComponentRef<UiTextWrapper>.From(added);
            Assert.True(reference.HasValue);
            Assert.NotNull(reference.Get());

            go.RemoveComponent<UiTextWrapper>();
            Assert.Null(reference.Get());
            Assert.False(reference.IsValid);
        }

        [Fact]
        public void ComponentRef_Empty_HasNoValue()
        {
            using var fixture = new FakeWorldFixture();

            Assert.False(ComponentRef<Transform>.Empty.HasValue);
            Assert.Null(ComponentRef<Transform>.Empty.Get());
            Assert.Equal(0UL, ComponentRef<Transform>.Empty.Uuid);
            Assert.Equal(ComponentRef<Transform>.Empty, ComponentRef<Transform>.FromUuid(0));
        }

        [Fact]
        public void Component_Owner_IsTheHoldingObject()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = fixture.World.CreateObject("Hero");
            UiTextWrapper added = go.AddComponent<UiTextWrapper>()!;

            Assert.Equal(go, added.Owner);
            Assert.NotEqual(0u, added.TypeId);
        }

        [Fact]
        public void Component_InvalidOwner_IsNotValid_AndDoesNotThrow()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = fixture.World.CreateObject("Hero");
            UiTextWrapper added = go.AddComponent<UiTextWrapper>()!;

            go.Destroy();

            Assert.False(added.IsValid);
            Assert.False(added.Owner.IsValid);
            Assert.Equal(0u, added.TypeId);
            Assert.Null(added.GetComponent<Transform>());
        }

        [Fact]
        public void Scene_QueriesAndCreates()
        {
            using var fixture = new FakeWorldFixture();
            fixture.World.CreateObject("Alpha");

            Assert.Equal("TestScene", Scene.Name);
            Assert.True(Scene.Generation > 0);

            GameObject found = Scene.Find("Alpha");
            Assert.True(found.IsValid);
            Assert.Equal("Alpha", found.Name);

            Assert.False(Scene.Find("Missing").IsValid);

            GameObject created = Scene.CreateGameObject("Beta");
            Assert.True(created.IsValid);
            Assert.Equal("Beta", created.Name);

            Assert.Equal(2, Scene.GameObjects.Count);
        }

        [Fact]
        public void Scene_GameObjects_IsSnapshot()
        {
            using var fixture = new FakeWorldFixture();
            fixture.World.CreateObject("A");

            var snapshot = Scene.GameObjects;
            fixture.World.CreateObject("B");

            // 快照不随后续变更改变 —— 从 API 形状上杜绝「边遍历边删」
            Assert.Single(snapshot);
            Assert.Equal(2, Scene.GameObjects.Count);
        }

        [Fact]
        public void Time_ForwardsToSource()
        {
            using var fixture = new FakeWorldFixture();
            fixture.World.DeltaTime = 0.5f;
            fixture.World.TotalTime = 12.0;
            fixture.World.TargetFps = 60;

            Assert.Equal(0.5f, Time.DeltaTime);
            Assert.Equal(12.0, Time.TotalTime);
            Assert.Equal(60, Time.TargetFps);

            Time.SetTargetFps(30);
            Assert.Equal(30, fixture.World.TargetFps);
        }

        [Fact]
        public void Input_ForwardsThreeStateSemantics()
        {
            using var fixture = new FakeWorldFixture();
            fixture.World.DownKeys.Add(KeyCode.Space);
            fixture.World.PressedKeys.Add(KeyCode.A);
            fixture.World.DownActions.Add("Jump");
            fixture.World.Axes["Horizontal"] = -1f;

            Assert.True(Input.IsKeyDown(KeyCode.Space));
            Assert.False(Input.IsKeyPressed(KeyCode.Space));

            Assert.True(Input.IsKeyPressed(KeyCode.A));
            Assert.False(Input.IsKeyDown(KeyCode.A));

            Assert.False(Input.IsKeyReleased(KeyCode.Space));
            Assert.True(Input.IsActionDown("Jump"));
            Assert.Equal(-1f, Input.GetAxis("Horizontal"));
            Assert.Equal(0f, Input.GetAxis("Unknown"));
        }

        [Fact]
        public void Debug_WritesToLogSink()
        {
            using var fixture = new FakeWorldFixture();

            Debug.LogInfo("hello");
            Debug.LogWarning("careful");
            Debug.LogError("bad");

            Assert.Equal(3, fixture.World.Logs.Count);
            Assert.Equal(ScriptLogLevel.Info, fixture.World.Logs[0].Level);
            Assert.Equal("hello", fixture.World.Logs[0].Message);
            Assert.Equal(ScriptLogLevel.Warning, fixture.World.Logs[1].Level);
            Assert.Equal(ScriptLogLevel.Error, fixture.World.Logs[2].Level);
        }

        [Fact]
        public void Debug_Assert_ThrowsAndLogs()
        {
            using var fixture = new FakeWorldFixture();

            Debug.Assert(true, "should pass");

            InvalidOperationException ex = Assert.Throws<InvalidOperationException>(
                () => Debug.Assert(false, "invariant broken"));
            Assert.Contains("invariant broken", ex.Message, StringComparison.Ordinal);
            Assert.Equal(ScriptLogLevel.Critical, fixture.World.Logs[0].Level);
        }

        [Fact]
        public void ScriptHost_NotAttached_ThrowsClearError()
        {
            ScriptHost.Detach();
            Assert.False(ScriptHost.IsAttached);

            InvalidOperationException ex = Assert.Throws<InvalidOperationException>(() => _ = Time.DeltaTime);
            Assert.Contains("ScriptHost.Attach", ex.Message, StringComparison.Ordinal);
        }

        [Fact]
        public void ScriptHost_AttachTwice_Warns()
        {
            using var fixture = new FakeWorldFixture();
            var second = new FakeWorld();

            ScriptHost.Attach(new ScriptWorld("Second", second, second, second, second));

            Assert.Contains(fixture.World.Logs, entry => entry.Level == ScriptLogLevel.Warning);
            Assert.Equal("Second", ScriptHost.Current.Name);
        }
    }

    /// <summary>值类型语义（Vector2 / Color / Rect / FieldValue）。</summary>
    public class ValueTypeTests
    {
        [Fact]
        public void Vector2_Arithmetic()
        {
            var a = new Vector2(1f, 2f);
            var b = new Vector2(3f, 4f);

            Assert.Equal(new Vector2(4f, 6f), a + b);
            Assert.Equal(new Vector2(-2f, -2f), a - b);
            Assert.Equal(new Vector2(2f, 4f), a * 2f);
            Assert.Equal(new Vector2(2f, 4f), 2f * a);
            Assert.Equal(new Vector2(3f, 8f), a * b);
            Assert.Equal(-a, new Vector2(-1f, -2f));
            Assert.Equal(11f, Vector2.Dot(a, b));
        }

        [Fact]
        public void Vector2_LengthAndNormalize()
        {
            Assert.Equal(5f, new Vector2(3f, 4f).Length, 4);
            Assert.Equal(25f, new Vector2(3f, 4f).SqrLength, 4);

            Vector2 normalized = new Vector2(3f, 4f).Normalized;
            Assert.Equal(1f, normalized.Length, 4);

            // 零向量单位化不产生 NaN
            Assert.Equal(Vector2.Zero, Vector2.Zero.Normalized);
        }

        [Fact]
        public void Vector2_WithComponent()
        {
            var v = new Vector2(1f, 2f);
            Assert.Equal(new Vector2(9f, 2f), v.WithX(9f));
            Assert.Equal(new Vector2(1f, 9f), v.WithY(9f));
        }

        [Fact]
        public void Vector2_EqualityAndHash()
        {
            var a = new Vector2(1f, 2f);
            var b = new Vector2(1f, 2f);

            Assert.Equal(a, b);
            Assert.True(a == b);
            Assert.False(a != b);
            Assert.Equal(a.GetHashCode(), b.GetHashCode());
        }

        [Fact]
        public void Color_DefaultsAndHelpers()
        {
            Assert.Equal(new Color(255, 255, 255, 255), Color.White);
            Assert.Equal(new Color(0, 0, 0, 0), Color.Transparent);
            Assert.Equal(new Color(1, 2, 3, 128), new Color(1, 2, 3).WithAlpha(128));
            Assert.Equal(new Color(1, 2, 3, 255), new Color(1, 2, 3));
        }

        [Fact]
        public void Color_LerpClampsAndRounds()
        {
            Assert.Equal(Color.Black.WithAlpha(255), Color.Lerp(Color.Black, Color.White, -1f));
            Assert.Equal(Color.White, Color.Lerp(Color.Black, Color.White, 2f));
            Assert.Equal(new Color(128, 128, 128, 255), Color.Lerp(Color.Black, Color.White, 0.5f));
        }

        [Fact]
        public void Rect_BoundsAndContains()
        {
            var rect = new Rect(10f, 20f, 30f, 40f);

            Assert.Equal(10f, rect.Left);
            Assert.Equal(20f, rect.Top);
            Assert.Equal(40f, rect.Right);
            Assert.Equal(60f, rect.Bottom);
            Assert.Equal(new Vector2(25f, 40f), rect.Center);
            Assert.Equal(new Vector2(30f, 40f), rect.Size);

            // 左上含、右下不含
            Assert.True(rect.Contains(new Vector2(10f, 20f)));
            Assert.True(rect.Contains(new Vector2(39.9f, 59.9f)));
            Assert.False(rect.Contains(new Vector2(40f, 60f)));
            Assert.False(rect.Contains(new Vector2(9f, 20f)));
        }

        [Fact]
        public void FieldValue_FactoriesCarryKind()
        {
            Assert.Equal(FieldKind.Bool, FieldValue.FromBool(true).Kind);
            Assert.Equal(FieldKind.Int32, FieldValue.FromInt32(1).Kind);
            Assert.Equal(FieldKind.UInt64, FieldValue.FromUInt64(1).Kind);
            Assert.Equal(FieldKind.Float, FieldValue.FromFloat(1f).Kind);
            Assert.Equal(FieldKind.AssetRef, FieldValue.FromAssetRef("a").Kind);
            Assert.Equal(FieldKind.String, FieldValue.FromString("a").Kind);
            Assert.Equal(FieldKind.Unknown, FieldValue.Unknown.Kind);
        }

        [Fact]
        public void FieldValue_NumericCoercion()
        {
            // 宽容策略：整数值可用 AsDouble，浮点可用 AsInt64（截断）
            Assert.Equal(2.0, FieldValue.FromInt32(2).AsDouble());
            Assert.Equal(3L, FieldValue.FromFloat(3.9f).AsInt64());
            Assert.True(FieldValue.FromInt32(1).IsNumeric);
            Assert.False(FieldValue.FromString("x").IsNumeric);
        }

        [Fact]
        public void FieldValue_UInt64_KeepsFullRange()
        {
            // ulong 的最大值塞进 long 会变负——AsUInt64 必须还原回原值
            const ulong big = ulong.MaxValue;
            FieldValue value = FieldValue.FromUInt64(big);
            Assert.Equal(big, value.AsUInt64());
            Assert.Equal(big, value.UInt64);
        }

        [Fact]
        public void FieldValue_ContainerAndStruct()
        {
            FieldValue container = FieldValue.FromContainer(new[]
            {
                FieldValue.FromInt32(1),
                FieldValue.FromInt32(2),
            });

            Assert.Equal(FieldKind.Container, container.Kind);
            Assert.Equal(2, container.Elements.Count);
            Assert.Equal(2L, container.Elements[1].AsInt64());

            FieldValue struct1 = FieldValue.FromStruct(new[]
            {
                new StructField("a", FieldValue.FromInt32(7)),
                new StructField("b", FieldValue.FromString("x")),
            });

            Assert.Equal(FieldKind.Struct, struct1.Kind);
            Assert.Equal(7L, struct1.Member("a")!.AsInt64());
            Assert.Equal("x", struct1.Member("b")!.String);
            Assert.Null(struct1.Member("missing"));
            Assert.Null(struct1.Member(null!));
        }

        [Fact]
        public void FieldValue_Unknown_HasEmptyCollections()
        {
            Assert.Empty(FieldValue.Unknown.Elements);
            Assert.Empty(FieldValue.Unknown.Members);
            Assert.Equal(0L, FieldValue.Unknown.AsInt64());
            Assert.Equal(0.0, FieldValue.Unknown.AsDouble());
            Assert.Equal("", FieldValue.Unknown.String);
        }
    }
}
