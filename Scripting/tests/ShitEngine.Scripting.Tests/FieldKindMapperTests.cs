using System;
using System.Collections.Generic;
using ShitEngine.Reflection;
using Xunit;

namespace ShitEngine.Tests
{
    /// <summary>
    /// <see cref="FieldKindMapper"/>：CLR 类型 → <see cref="FieldKind"/>。
    /// </summary>
    /// <remarks>
    /// 判定顺序的用例（<c>bool</c> 先于整型、<c>enum</c> 先于整型、
    /// <c>string</c> 先于容器）不是形式主义：顺序错了会静默串类型，
    /// 而串类型在序列化层表现为「字段消失」或「内存越界」，都是难查的。
    /// </remarks>
    public class FieldKindMapperTests
    {
        [Fact]
        public void Scalars_MapToExpectedKinds()
        {
            Assert.Equal(FieldKind.Bool, FieldKindMapper.Of(typeof(bool)));
            Assert.Equal(FieldKind.Int32, FieldKindMapper.Of(typeof(int)));
            Assert.Equal(FieldKind.Int32, FieldKindMapper.Of(typeof(short)));
            Assert.Equal(FieldKind.Int32, FieldKindMapper.Of(typeof(sbyte)));
            Assert.Equal(FieldKind.Int64, FieldKindMapper.Of(typeof(long)));
            Assert.Equal(FieldKind.UInt32, FieldKindMapper.Of(typeof(uint)));
            Assert.Equal(FieldKind.UInt32, FieldKindMapper.Of(typeof(ushort)));
            Assert.Equal(FieldKind.UInt32, FieldKindMapper.Of(typeof(byte)));
            Assert.Equal(FieldKind.UInt64, FieldKindMapper.Of(typeof(ulong)));
            Assert.Equal(FieldKind.Float, FieldKindMapper.Of(typeof(float)));
            Assert.Equal(FieldKind.Double, FieldKindMapper.Of(typeof(double)));
            Assert.Equal(FieldKind.String, FieldKindMapper.Of(typeof(string)));
        }

        [Fact]
        public void EngineValueTypes_MapToTheirKinds()
        {
            Assert.Equal(FieldKind.Vector2, FieldKindMapper.Of(typeof(Vector2)));
            Assert.Equal(FieldKind.Color, FieldKindMapper.Of(typeof(Color)));
            Assert.Equal(FieldKind.Rect, FieldKindMapper.Of(typeof(Rect)));
        }

        [Fact]
        public void Enum_MapsToEnum_NotIntegral()
        {
            // enum 的底层类型是整型——顺序错会让它落成 Int32，
            // 检查器就从「常量下拉」退化成「裸数字」。
            Assert.Equal(FieldKind.Enum, FieldKindMapper.Of(typeof(FieldKind)));
            Assert.Equal(FieldKind.Enum, FieldKindMapper.Of(typeof(MouseButton)));
        }

        [Fact]
        public void String_IsNotTreatedAsContainer()
        {
            // string 是 IEnumerable<char>——先判容器会把它当数组序列化。
            Assert.Equal(FieldKind.String, FieldKindMapper.Of(typeof(string)));
            Assert.False(FieldKindMapper.IsSupportedContainer(typeof(string), out _, out _));
        }

        [Fact]
        public void ComponentRef_MapsToComponentRef()
        {
            Assert.Equal(FieldKind.ComponentRef, FieldKindMapper.Of(typeof(ComponentRef<Transform>)));
            Assert.True(FieldKindMapper.IsComponentRef(typeof(ComponentRef<Transform>)));
            Assert.False(FieldKindMapper.IsComponentRef(typeof(Transform)));
        }

        [Fact]
        public void Nullable_IsRejected()
        {
            // 「没有值」在 FieldValue 里没有表示；支持可空等于引入第三态，
            // 而 C++ 侧没有对应物。明确降级 Unknown 而不是静默当成 int。
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(int?)));
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(Vector2?)));
        }

        [Fact]
        public void UnsupportedTypes_MapToUnknown()
        {
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(object)));
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(decimal)));
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(DateTime)));
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(Action)));
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(Dictionary<string, int>)));
        }

        [Fact]
        public void ArrayOfSupported_IsContainer()
        {
            Assert.Equal(FieldKind.Container, FieldKindMapper.Of(typeof(int[])));
            Assert.Equal(FieldKind.Container, FieldKindMapper.Of(typeof(string[])));
            Assert.True(FieldKindMapper.IsSupportedContainer(typeof(float[]), out FieldKind elementKind, out Type? elementType));
            Assert.Equal(FieldKind.Float, elementKind);
            Assert.Equal(typeof(float), elementType);
        }

        [Fact]
        public void ListOfSupported_IsContainer()
        {
            Assert.Equal(FieldKind.Container, FieldKindMapper.Of(typeof(List<int>)));
            Assert.True(FieldKindMapper.IsSupportedContainer(typeof(List<string>), out FieldKind elementKind, out _));
            Assert.Equal(FieldKind.String, elementKind);
        }

        [Fact]
        public void ArrayOfUnsupported_IsUnknown()
        {
            // 元素不可编解码 → 整个容器降级，与 C++ FieldKindOf 同一取舍
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(object[])));
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(decimal[])));
        }

        [Fact]
        public void JaggedArray_IsRejected()
        {
            // 直接嵌套容器不支持 —— 与 C++ vector<vector<T>> 降为 Unknown 完全一致。
            // 半支持会静默丢数据（能读出来写不回去）。
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(int[][])));
            Assert.False(FieldKindMapper.IsSupportedContainer(typeof(int[][]), out _, out _));
        }

        [Fact]
        public void NestedList_IsRejected()
        {
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(List<List<int>>)));
            Assert.False(FieldKindMapper.IsSupportedContainer(typeof(List<List<int>>), out _, out _));
        }

        [Fact]
        public void MultiDimensionalArray_IsRejected()
        {
            Assert.Equal(FieldKind.Unknown, FieldKindMapper.Of(typeof(int[,])));
        }

        [Fact]
        public void ElementTypeName_EmptyForScalars_NonEmptyForScripts()
        {
            Assert.Equal("", FieldKindMapper.ElementTypeNameOf(typeof(int)));
            Assert.Equal("", FieldKindMapper.ElementTypeNameOf(typeof(string)));
            Assert.Equal("", FieldKindMapper.ElementTypeNameOf(null));
            Assert.Equal(nameof(SampleNested), FieldKindMapper.ElementTypeNameOf(typeof(SampleNested)));
        }

        [Fact]
        public void Of_ThrowsOnNull()
        {
            Assert.Throws<ArgumentNullException>(() => FieldKindMapper.Of(null!));
        }

        private sealed class SampleNested : ScriptBehaviour
        {
        }
    }
}
