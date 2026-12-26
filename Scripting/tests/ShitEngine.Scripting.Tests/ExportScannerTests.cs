using System;
using System.Collections.Generic;
using System.Linq;
using ShitEngine.Reflection;
using Xunit;

namespace ShitEngine.Tests
{
    /// <summary>
    /// <see cref="ExportScanner"/>：<c>[Export]</c> → <see cref="ExportedMember"/> 的完整链路。
    /// </summary>
    /// <remarks>
    /// 这些用例对应 C++ 侧 <c>Tests/test_container.cpp</c> 与反射一致性用例的托管镜像：
    /// 它们保证「扫描结果能直接填进 <c>TypeInfo</c>」，而填错的表现是
    /// 检查器显示错误控件 / 序列化丢字段——没有编译错误可依赖。
    /// </remarks>
    public class ExportScannerTests
    {
        [Fact]
        public void Scan_CollectsFieldsAndProperties()
        {
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            Assert.Equal("ScanTarget", descriptor.Name);
            Assert.Equal("ShitEngine.Tests.ScanTarget", descriptor.QualifiedName);
            Assert.Equal("扫描目标", descriptor.EffectiveDisplayName);
            Assert.Equal("Test", descriptor.Category);

            List<string> names = Names(descriptor);
            Assert.Contains("Speed", names);          // 属性
            Assert.Contains("Lives", names);          // 字段
            Assert.Contains("TexturePath", names);    // 资产字段
            Assert.DoesNotContain("Unmarked", names); // 无特性 → 不导出
        }

        [Fact]
        public void ScriptComponentAttribute_HasNoMultiInstanceSwitch()
        {
            // 「每类型一组件」是引擎硬约束（ARCHITECTURE_ROADMAP.md §5 D6）：
            // 同一个 GameObject 上，每种脚本类型至多挂一个实例。
            // SDK 不提供多实例开关——曾经的 AllowMultiple 从未被引擎读取，
            // 设成 true 只会静默无效；设成 false 又是废话。删除它，让"想挂多份"
            // 的人在设计期就撞上编译错误，而不是运行期发现第二份被静默丢弃。
            Assert.Null(typeof(ScriptComponentAttribute).GetProperty("AllowMultiple"));

            string[] properties = typeof(ScriptComponentAttribute)
                .GetProperties(System.Reflection.BindingFlags.Public
                    | System.Reflection.BindingFlags.Instance
                    | System.Reflection.BindingFlags.DeclaredOnly)
                .Select(p => p.Name)
                .OrderBy(n => n, StringComparer.Ordinal)
                .ToArray();
            Assert.Equal(new[] { "Category", "DisplayName" }, properties);
        }

        [Fact]
        public void Scan_MapsKindsCorrectly()
        {
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            Assert.Equal(FieldKind.Float, Find(descriptor, "Speed").Kind);
            Assert.Equal(FieldKind.Int32, Find(descriptor, "Lives").Kind);
            Assert.Equal(FieldKind.Bool, Find(descriptor, "Grounded").Kind);
            Assert.Equal(FieldKind.Vector2, Find(descriptor, "Offset").Kind);
            Assert.Equal(FieldKind.Enum, Find(descriptor, "Mode").Kind);
            Assert.Equal(FieldKind.String, Find(descriptor, "Label").Kind);
        }

        [Fact]
        public void Scan_PromotesAssetTypeToAssetRef()
        {
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            ExportedMember texture = Find(descriptor, "TexturePath");
            Assert.Equal(FieldKind.AssetRef, texture.Kind);
            Assert.Equal(AssetType.Texture, texture.Meta.AssetType);
        }

        [Fact]
        public void Scan_AssetTypeOnNonString_DegradesToUnknown()
        {
            // 声明资产类型但成员不是字符串：配置错误。明确降级而不是猜，
            // 因为「猜一个宽度」正是 AUDIT.md S3 那类内存破坏的根因。
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(BadAssetDeclaration));
            Assert.Equal(FieldKind.Unknown, Find(descriptor, "BadAsset").Kind);
        }

        [Fact]
        public void Scan_MapsMetaFields()
        {
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            ExportedMember speed = Find(descriptor, "Speed");
            Assert.Equal("移动速度", speed.Meta.DisplayName);
            Assert.Equal("像素/秒", speed.Meta.Tooltip);
            Assert.Equal(0.0f, speed.Meta.Min);
            Assert.Equal(20.0f, speed.Meta.Max);
            Assert.Equal(0.1f, speed.Meta.Step);
            Assert.Equal("Movement", speed.Meta.Category);
            Assert.Equal("px/s", speed.Meta.Unit);
            Assert.True(speed.Meta.HasRange);
        }

        [Fact]
        public void Scan_MetaWithoutRange_HasRangeIsFalse()
        {
            // min == max 视为「无限制」，与 C++ RangeMeta 的约定一致
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));
            Assert.False(Find(descriptor, "Lives").Meta.HasRange);
        }

        [Fact]
        public void Scan_ReadOnly_And_SerializeAlways_AreIndependent()
        {
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            ExportedMember carried = Find(descriptor, "Carried");
            Assert.True(carried.Meta.ReadOnly);
            Assert.True(carried.Meta.SerializeAlways);
            Assert.True(carried.ShouldSerialize);
            Assert.False(carried.IsEditable);

            ExportedMember label = Find(descriptor, "Label");
            Assert.True(label.Meta.ReadOnly);
            Assert.False(label.Meta.SerializeAlways);
            // readOnly 且没有 serializeAlways → 不落盘（与 C++ FieldCodec::ShouldSerialize 一致）
            Assert.False(label.ShouldSerialize);
        }

        [Fact]
        public void Scan_Container_GetsElementDescriptor()
        {
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            ExportedMember scores = Find(descriptor, "Scores");
            Assert.Equal(FieldKind.Container, scores.Kind);
            Assert.Equal(FieldKind.Int32, scores.ElementKind);
            Assert.Equal("", scores.ElementTypeName);

            ExportedMember tags = Find(descriptor, "Tags");
            Assert.Equal(FieldKind.Container, tags.Kind);
            Assert.Equal(FieldKind.String, tags.ElementKind);
        }

        [Fact]
        public void Scan_BaseMembersComeFirst()
        {
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(DerivedScript));

            List<string> names = Names(descriptor);
            Assert.Equal(new[] { "BaseValue", "DerivedValue" }, names.ToArray());
        }

        [Fact]
        public void Scan_ShadowedMember_KeepsMostDerived()
        {
            // new 隐藏同名字段：只保留最派生的，避免序列化出重复键
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ShadowingScript));

            int count = 0;
            foreach (ExportedMember m in descriptor.Members)
            {
                if (string.Equals(m.Name, "BaseValue", StringComparison.Ordinal)) count++;
            }

            Assert.Equal(1, count);
        }

        [Fact]
        public void Scan_ReadRoundTrip_ThroughFieldValue()
        {
            var script = new ScanTarget
            {
                Speed = 12.5f,
                Lives = 7,
                Grounded = true,
                Offset = new Vector2(3f, 4f),
                Mode = ScanMode.Hard,
                Label = "hi",
                TexturePath = "Assets/hero.png",
                Scores = new[] { 1, 2, 3 },
                Tags = new List<string> { "a", "b" },
            };

            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            Assert.Equal(12.5f, Find(descriptor, "Speed").Read(script).AsDouble());
            Assert.Equal(7, Find(descriptor, "Lives").Read(script).AsInt64());
            Assert.True(Find(descriptor, "Grounded").Read(script).Bool);
            Assert.Equal(new Vector2(3f, 4f), Find(descriptor, "Offset").Read(script).Vector2);
            Assert.Equal((long)ScanMode.Hard, Find(descriptor, "Mode").Read(script).AsInt64());
            Assert.Equal("hi", Find(descriptor, "Label").Read(script).String);
            Assert.Equal("Assets/hero.png", Find(descriptor, "TexturePath").Read(script).String);

            FieldValue scores = Find(descriptor, "Scores").Read(script);
            Assert.Equal(FieldKind.Container, scores.Kind);
            Assert.Equal(3, scores.Elements.Count);
            Assert.Equal(2, scores.Elements[1].AsInt64());

            FieldValue tags = Find(descriptor, "Tags").Read(script);
            Assert.Equal(2, tags.Elements.Count);
            Assert.Equal("b", tags.Elements[1].String);
        }

        [Fact]
        public void Scan_WriteRoundTrip_ThroughFieldValue()
        {
            var script = new ScanTarget();
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            Assert.True(Find(descriptor, "Speed").Write(script, FieldValue.FromFloat(9.5f)));
            Assert.Equal(9.5f, script.Speed);

            Assert.True(Find(descriptor, "Lives").Write(script, FieldValue.FromInt32(3)));
            Assert.Equal(3, script.Lives);

            Assert.True(Find(descriptor, "Grounded").Write(script, FieldValue.FromBool(true)));
            Assert.True(script.Grounded);

            Assert.True(Find(descriptor, "Offset").Write(script, FieldValue.FromVector2(new Vector2(1f, 2f))));
            Assert.Equal(new Vector2(1f, 2f), script.Offset);

            Assert.True(Find(descriptor, "Mode").Write(script, FieldValue.FromEnum((long)ScanMode.Hard)));
            Assert.Equal(ScanMode.Hard, script.Mode);

            Assert.True(Find(descriptor, "TexturePath").Write(script, FieldValue.FromAssetRef("Assets/x.png")));
            Assert.Equal("Assets/x.png", script.TexturePath);
        }

        [Fact]
        public void Scan_WriteContainer_RoundTrip()
        {
            var script = new ScanTarget();
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            FieldValue arrayValue = FieldValue.FromContainer(new[]
            {
                FieldValue.FromInt32(4),
                FieldValue.FromInt32(5),
            });

            Assert.True(Find(descriptor, "Scores").Write(script, arrayValue));
            Assert.Equal(new[] { 4, 5 }, script.Scores);

            FieldValue listValue = FieldValue.FromContainer(new[]
            {
                FieldValue.FromString("x"),
            });

            Assert.True(Find(descriptor, "Tags").Write(script, listValue));
            Assert.Equal(new[] { "x" }, script.Tags.ToArray());
        }

        [Fact]
        public void Scan_WriteContainer_MismatchedKind_LeavesFieldUnchanged()
        {
            // 「要么全成、要么不动」：半新半旧的数据比失败更糟
            var script = new ScanTarget { Scores = new[] { 9 } };
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            FieldValue wrong = FieldValue.FromContainer(new[] { FieldValue.FromString("not a number") });
            Assert.False(Find(descriptor, "Scores").Write(script, wrong));
            Assert.Equal(new[] { 9 }, script.Scores);
        }

        [Fact]
        public void Scan_WriteMismatchedKind_ReturnsFalse_FieldUnchanged()
        {
            var script = new ScanTarget { Speed = 5.0f };
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            // 数值类宽容：浮点字段接受整数（旧存档里 1 与 1.0 不该丢字段）
            Assert.True(Find(descriptor, "Speed").Write(script, FieldValue.FromInt32(3)));
            Assert.Equal(3.0f, script.Speed);

            // 字符串字段不接受数值，字段保持不变
            script.Label = "keep";
            Assert.False(Find(descriptor, "Label").Write(script, FieldValue.FromInt32(1)));
            Assert.Equal("keep", script.Label);
        }

        [Fact]
        public void Scan_GetOnlyProperty_WriteReturnsFalse()
        {
            // 只有 getter 的属性：写恒失败，值不变（与 C++ 侧无 setter 的属性同义）
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ReadOnlyPropertyScript));
            var script = new ReadOnlyPropertyScript { Backing = 4.0f };

            ExportedMember computed = Find(descriptor, "Computed");
            Assert.False(computed.Write(script, FieldValue.FromFloat(2.0f)));
            Assert.Equal(8.0, computed.Read(script).AsDouble());
        }

        [Fact]
        public void Scan_QualifiedNameUsesClrFullName()
        {
            // 反射表的 qualifiedName 就是 CLR FullName（嵌套类型用 '+' 连接）。
            // 不做美化：这个名字要能原样喂给 TypeRegistry。
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));
            Assert.Equal(typeof(ScanTarget).FullName, descriptor.QualifiedName);
            Assert.Equal(nameof(ScanTarget), descriptor.Name);
        }

        [Fact]
        public void Scan_RejectsNonScriptType()
        {
            Assert.Throws<ArgumentException>(() => ExportScanner.Scan(typeof(object)));
            Assert.Throws<ArgumentException>(() => ExportScanner.Scan(typeof(AbstractScript)));
        }

        [Fact]
        public void Scan_ThrowsOnNull()
        {
            Assert.Throws<ArgumentNullException>(() => ExportScanner.Scan(null!));
        }

        [Fact]
        public void IsScriptComponent_RequiresAttribute_AndConcrete()
        {
            Assert.True(ExportScanner.IsScriptComponent(typeof(ScanTarget)));
            Assert.False(ExportScanner.IsScriptComponent(typeof(AbstractScript)));
            Assert.False(ExportScanner.IsScriptComponent(typeof(PlainNoAttribute)));
            Assert.False(ExportScanner.IsScriptComponent(typeof(object)));
            Assert.False(ExportScanner.IsScriptComponent(null!));
        }

        [Fact]
        public void Scan_ComponentRef_MapsToComponentRefKind()
        {
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(typeof(ScanTarget));

            ExportedMember target = Find(descriptor, "Target");
            Assert.Equal(FieldKind.ComponentRef, target.Kind);

            var script = new ScanTarget();
            Assert.True(target.Write(script, FieldValue.FromComponentRef(12345)));
            Assert.Equal(12345UL, script.Target.Uuid);
            Assert.Equal(12345UL, target.Read(script).AsUInt64());
        }

        private static List<string> Names(ScriptTypeDescriptor descriptor)
        {
            var names = new List<string>();
            foreach (ExportedMember m in descriptor.Members)
            {
                names.Add(m.Name);
            }

            return names;
        }

        private static ExportedMember Find(ScriptTypeDescriptor descriptor, string name)
        {
            foreach (ExportedMember m in descriptor.Members)
            {
                if (string.Equals(m.Name, name, StringComparison.Ordinal))
                {
                    return m;
                }
            }

            throw new InvalidOperationException($"未找到导出成员 {name}");
        }
    }

    public enum ScanMode
    {
        Normal,
        Hard,
    }

    [ScriptComponent(DisplayName = "扫描目标", Category = "Test")]
    public class ScanTarget : ScriptBehaviour
    {
        [Export(DisplayName = "移动速度", Tooltip = "像素/秒", Min = 0f, Max = 20f, Step = 0.1f,
                Group = "Movement", Unit = "px/s")]
        public float Speed { get; set; }

        [Export]
        public int Lives;

        [Export]
        public bool Grounded;

        [Export]
        public Vector2 Offset;

        [Export]
        public ScanMode Mode;

        [Export(ReadOnly = true)]
        public string Label { get; set; } = "";

        [Export(ReadOnly = true, SerializeAlways = true)]
        public string Carried { get; set; } = "";

        [Export(AssetType = AssetType.Texture)]
        public string TexturePath { get; set; } = "";

        [Export]
        public int[] Scores = Array.Empty<int>();

        [Export]
        public List<string> Tags = new List<string>();

        [Export]
        public ComponentRef<Transform> Target;

        public string Unmarked { get; set; } = "";
    }

    [ScriptComponent]
    public class ReadOnlyPropertyScript : ScriptBehaviour
    {
        public float Backing { get; set; } = 4.0f;

        // 只有 getter 的属性：写恒失败（与 C++ 侧无 setter 的属性同义）
        [Export]
        public float Computed => Backing * 2.0f;
    }

    [ScriptComponent]
    public abstract class AbstractScript : ScriptBehaviour
    {
    }

    public class PlainNoAttribute : ScriptBehaviour
    {
    }

    public class BaseScript : ScriptBehaviour
    {
        [Export]
        public int BaseValue { get; set; }
    }

    [ScriptComponent]
    public class DerivedScript : BaseScript
    {
        [Export]
        public int DerivedValue { get; set; }
    }

    [ScriptComponent]
    public class ShadowingScript : BaseScript
    {
        [Export]
        public new int BaseValue { get; set; }
    }

    [ScriptComponent]
    public class BadAssetDeclaration : ScriptBehaviour
    {
        [Export(AssetType = AssetType.Texture)]
        public int BadAsset { get; set; }
    }
}
