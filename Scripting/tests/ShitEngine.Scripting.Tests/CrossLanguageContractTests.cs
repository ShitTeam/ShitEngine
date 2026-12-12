using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using ShitEngine.Reflection;
using Xunit;

namespace ShitEngine.Tests
{
    /// <summary>
    /// 跨语言契约一致性 —— 托管侧枚举/布局必须与 C++ 侧逐项相等。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 这些用例唯一的价值就是「C++ 侧改了而托管侧忘了改时立刻红」。
    /// 它们<b>刻意写死数字</b>而不是引用常量：如果测试也写成
    /// <c>Assert.Equal((byte)FieldKind.Container, (byte)FieldKind.Container)</c>
    /// 就什么也校验不了。
    /// </para>
    /// <para>
    /// 数值来源：<c>Engine/include/ShitEngine/Reflection/FieldKind.h</c>
    /// 的 <c>enum class FieldKind : std::uint8_t</c> / <c>enum class AssetType : std::uint8_t</c>。
    /// </para>
    /// </remarks>
    public class CrossLanguageContractTests
    {
        [Fact]
        public void FieldKind_NumericValues_MatchCpp()
        {
            Assert.Equal(0, (byte)FieldKind.Unknown);
            Assert.Equal(1, (byte)FieldKind.Bool);
            Assert.Equal(2, (byte)FieldKind.Int32);
            Assert.Equal(3, (byte)FieldKind.Int64);
            Assert.Equal(4, (byte)FieldKind.UInt32);
            Assert.Equal(5, (byte)FieldKind.UInt64);
            Assert.Equal(6, (byte)FieldKind.Float);
            Assert.Equal(7, (byte)FieldKind.Double);
            Assert.Equal(8, (byte)FieldKind.String);
            Assert.Equal(9, (byte)FieldKind.Vector2);
            Assert.Equal(10, (byte)FieldKind.Color);
            Assert.Equal(11, (byte)FieldKind.Rect);
            Assert.Equal(12, (byte)FieldKind.Enum);
            Assert.Equal(13, (byte)FieldKind.ComponentRef);
            Assert.Equal(14, (byte)FieldKind.AssetRef);
            Assert.Equal(15, (byte)FieldKind.Container);
            Assert.Equal(16, (byte)FieldKind.Struct);
        }

        [Fact]
        public void FieldKind_HasExactly17Members()
        {
            // 加一项就该同步改这个数字——那是提醒「检查 C++ 侧是否有对应项」的时刻，
            // 不是测试噪音。
            Assert.Equal(17, Enum.GetValues<FieldKind>().Length);
        }

        [Fact]
        public void AssetType_NumericValues_MatchCpp()
        {
            Assert.Equal(0, (byte)AssetType.None);
            Assert.Equal(1, (byte)AssetType.Any);
            Assert.Equal(2, (byte)AssetType.Texture);
            Assert.Equal(3, (byte)AssetType.Audio);
            Assert.Equal(4, (byte)AssetType.Font);
            Assert.Equal(5, (byte)AssetType.Animation);
            Assert.Equal(6, (byte)AssetType.Scene);
            Assert.Equal(7, (byte)AssetType.Prefab);
        }

        [Fact]
        public void AssetType_HasExactly8Members()
        {
            Assert.Equal(8, Enum.GetValues<AssetType>().Length);
        }

        [Fact]
        public void Vector2_Layout_MatchesGlmVec2()
        {
            // glm::vec2 = 两个连续 float = 8 字节。布局错了，将来 C ABI 按值传参会静默读垃圾。
            Assert.Equal(8, Marshal.SizeOf<Vector2>());
        }

        [Fact]
        public void Color_Layout_MatchesCppColor()
        {
            // C++ Shit::Color = 4 × uint8_t = 4 字节（**不是** glm::vec4 的 16 字节）
            Assert.Equal(4, Marshal.SizeOf<Color>());
        }

        [Fact]
        public void Rect_Layout_MatchesCppRect()
        {
            // C++ Shit::Rect = x, y, w, h 四个 float = 16 字节
            Assert.Equal(16, Marshal.SizeOf<Rect>());
        }

        [Fact]
        public void ScriptLogLevel_OrderMatchesSpdlog()
        {
            // spdlog: trace=0, debug=1, info=2, warn=3, err=4, critical=5
            Assert.Equal(0, (int)ScriptLogLevel.Trace);
            Assert.Equal(1, (int)ScriptLogLevel.Debug);
            Assert.Equal(2, (int)ScriptLogLevel.Info);
            Assert.Equal(3, (int)ScriptLogLevel.Warning);
            Assert.Equal(4, (int)ScriptLogLevel.Error);
            Assert.Equal(5, (int)ScriptLogLevel.Critical);
        }

        [Theory]
        [InlineData(KeyCode.A, 4)]
        [InlineData(KeyCode.Z, 29)]
        [InlineData(KeyCode.Num1, 30)]
        [InlineData(KeyCode.Num0, 39)]
        [InlineData(KeyCode.Return, 40)]
        [InlineData(KeyCode.Space, 44)]
        [InlineData(KeyCode.F1, 58)]
        [InlineData(KeyCode.F12, 69)]
        [InlineData(KeyCode.Right, 79)]
        [InlineData(KeyCode.Up, 82)]
        [InlineData(KeyCode.Keypad0, 98)]
        [InlineData(KeyCode.F24, 115)]
        [InlineData(KeyCode.LeftControl, 224)]
        [InlineData(KeyCode.RightGui, 231)]
        public void KeyCode_NumericValues_MatchSdlScancode(KeyCode key, int expected)
        {
            // SDL3 的 SDL_Scancode 值（Engine/include/ShitEngine/Input/KeyCode.h 直接引用它）。
            // 抽查关键锚点：字母起点、数字起点、控制键、功能键首尾、方向键、修饰键。
            Assert.Equal(expected, (int)key);
        }

        [Theory]
        [InlineData(MouseButton.Left, 1)]
        [InlineData(MouseButton.Middle, 2)]
        [InlineData(MouseButton.Right, 3)]
        [InlineData(MouseButton.XButton1, 4)]
        [InlineData(MouseButton.XButton2, 5)]
        public void MouseButton_NumericValues_MatchSdl(MouseButton button, int expected)
        {
            Assert.Equal(expected, (int)button);
        }
    }

    /// <summary>
    /// 内建组件名字常量必须与 <c>Engine/generated/reflection/*.gen.h</c> 的注册名一致。
    /// </summary>
    /// <remarks>
    /// 名字错了编译期不报、运行期表现为「组件找不到」，是最难定位的一类问题。
    /// 这里钉住拼写，改名时测试立刻红。
    /// </remarks>
    public class BuiltInComponentNamesTests
    {
        [Fact]
        public void Names_MatchReflectionRegistrySpelling()
        {
            Assert.Equal("TransformComponent", BuiltInComponentNames.Transform);
            Assert.Equal("CameraComponent", BuiltInComponentNames.Camera);
            Assert.Equal("RendererComponent", BuiltInComponentNames.Renderer);
            Assert.Equal("SpriteRenderer", BuiltInComponentNames.SpriteRenderer);
            Assert.Equal("AudioSource", BuiltInComponentNames.AudioSource);
            Assert.Equal("AnimationComponent", BuiltInComponentNames.Animation);
            Assert.Equal("Animator", BuiltInComponentNames.Animator);
            Assert.Equal("Tilemap", BuiltInComponentNames.Tilemap);
            Assert.Equal("RigidBody2D", BuiltInComponentNames.RigidBody2D);
            Assert.Equal("BoxCollider2D", BuiltInComponentNames.BoxCollider2D);
            Assert.Equal("CircleCollider2D", BuiltInComponentNames.CircleCollider2D);
            Assert.Equal("Joint2D", BuiltInComponentNames.Joint2D);
            Assert.Equal("UICanvas", BuiltInComponentNames.UiCanvas);
            Assert.Equal("UIImage", BuiltInComponentNames.UiImage);
            Assert.Equal("UIText", BuiltInComponentNames.UiText);
            Assert.Equal("UIButton", BuiltInComponentNames.UiButton);
            Assert.Equal("UITextInput", BuiltInComponentNames.UiTextInput);
            Assert.Equal("UITextArea", BuiltInComponentNames.UiTextArea);
            Assert.Equal("UITextBox", BuiltInComponentNames.UiTextBox);
            Assert.Equal("UITransform", BuiltInComponentNames.UiTransform);
        }

        [Fact]
        public void All_ContainsEveryConstant_NoDuplicates()
        {
            var seen = new HashSet<string>(StringComparer.Ordinal);
            foreach (string name in BuiltInComponentNames.All)
            {
                Assert.True(seen.Add(name), $"重复的内建组件名：{name}");
            }

            Assert.Equal(20, BuiltInComponentNames.All.Count);
        }

        [Fact]
        public void Transform_UsesNativeComponentMapping()
        {
            // Transform 与引擎类型不同名（Transform ↔ TransformComponent），
            // 必须靠特性声明——靠命名约定会猜错。
            Assert.Equal("TransformComponent", ComponentTypeNames.Of<Transform>());
        }

        [Fact]
        public void NonAttributedType_UsesFullName()
        {
            // 脚本组件没有 NativeComponent，回退到 C# 全名（= 反射表 qualifiedName）。
            // 嵌套类型的 FullName 用 '+' 连接外层类——与 CLR 的规则一致，不做美化：
            // 这个名字要能原样喂给 TypeRegistry，改造它反而会让查找失败。
            Assert.Equal(
                "ShitEngine.Tests.BuiltInComponentNamesTests+PlainScript",
                ComponentTypeNames.Of<PlainScript>());
        }

        private sealed class PlainScript : ScriptBehaviour
        {
        }
    }
}
