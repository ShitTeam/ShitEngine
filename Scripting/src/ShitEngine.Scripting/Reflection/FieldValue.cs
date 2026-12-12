using System;
using System.Collections.Generic;

namespace ShitEngine.Reflection
{
    /// <summary>
    /// 字段值的中立载体 —— C++ <c>Shit::FieldValue</c> 的托管对等物。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 为什么托管侧也需要这个「多余」的中间类型：<c>FieldValue</c> 的唯一目的就是
    /// <b>与宿主对象的内存布局无关</b>。C++ 字段的值在 <c>obj + offset</c>；
    /// C# 字段的值在托管堆上、由 <c>GCHandle</c> 持有。两边要共用同一套序列化 /
    /// 检查器 / 撤销栈代码，取值范围就必须经过一个布局无关的表示。
    /// </para>
    /// <para>
    /// 与 C++ 结构体的对应关系（字段名故意不同，见括号）：
    /// <list type="bullet">
    /// <item><see cref="Kind"/>（<c>kind</c>）——语义类别，见 <see cref="FieldKind"/>。</item>
    /// <item><see cref="Bool"/>（<c>b</c>）——<see cref="FieldKind.Bool"/>。</item>
    /// <item><see cref="Int64"/>（<c>i</c>）——全部整数与枚举、引用；C# 无法把
    /// <c>ulong</c> 塞进 <c>long</c> 而不丢位，因此另有 <see cref="UInt64"/>。</item>
    /// <item><see cref="Double"/>（<c>d</c>）——<c>float</c> / <c>double</c>。</item>
    /// <item><see cref="String"/>（<c>str</c>）——<c>String</c> / <c>AssetRef</c>。</item>
    /// <item><see cref="Vector2"/> / <see cref="Color"/> / <see cref="Rect"/>——同名。</item>
    /// <item><see cref="Elements"/>（<c>elements</c>）——<see cref="FieldKind.Container"/>。</item>
    /// <item><see cref="Members"/>（<c>members</c>）——<see cref="FieldKind.Struct"/>。</item>
    /// </list>
    /// </para>
    /// <para>
    /// <b>刻意做成不可变 + 静态工厂</b>：C++ 侧是可变结构体（就地改 <c>.b</c> 再复用），
    /// 托管侧用工厂构造，避免「同一个 FieldValue 被两个回调同时改写」这种
    /// 在超长生命周期对象（脚本实例跨帧存活）上极易出现的问题。
    /// </para>
    /// </remarks>
    public sealed class FieldValue
    {
        /// <summary>语义类别。</summary>
        public FieldKind Kind { get; }

        /// <summary><see cref="FieldKind.Bool"/> 的载荷。</summary>
        public bool Bool { get; }

        /// <summary>有符号整数载荷（含 <see cref="FieldKind.Enum"/> / <see cref="FieldKind.ComponentRef"/>）。</summary>
        public long Int64 { get; }

        /// <summary>无符号整数载荷（<see cref="FieldKind.UInt32"/> / <see cref="FieldKind.UInt64"/>）。</summary>
        public ulong UInt64 { get; }

        /// <summary>浮点载荷（<see cref="FieldKind.Float"/> / <see cref="FieldKind.Double"/>）。</summary>
        public double Double { get; }

        /// <summary>字符串载荷（<see cref="FieldKind.String"/> / <see cref="FieldKind.AssetRef"/>）。</summary>
        public string String { get; }

        /// <summary>向量载荷。</summary>
        public Vector2 Vector2 { get; }

        /// <summary>颜色载荷。</summary>
        public Color Color { get; }

        /// <summary>矩形载荷。</summary>
        public Rect Rect { get; }

        /// <summary><see cref="FieldKind.Container"/> 的元素列表（只读视图；元素自身的 Kind 各自独立）。</summary>
        public IReadOnlyList<FieldValue> Elements { get; }

        /// <summary><see cref="FieldKind.Struct"/> 的成员列表（有序，顺序 = 类型注册顺序，保证序列化确定性）。</summary>
        public IReadOnlyList<StructField> Members { get; }

        private static readonly FieldValue[] NoElements = Array.Empty<FieldValue>();
        private static readonly StructField[] NoMembers = Array.Empty<StructField>();

        private FieldValue(
            FieldKind kind,
            bool b = false,
            long i = 0,
            ulong u = 0,
            double d = 0.0,
            string str = "",
            Vector2? vec2 = null,
            Color? color = null,
            Rect? rect = null,
            IReadOnlyList<FieldValue>? elements = null,
            IReadOnlyList<StructField>? members = null)
        {
            Kind = kind;
            Bool = b;
            Int64 = i;
            UInt64 = u;
            Double = d;
            String = str;
            Vector2 = vec2 ?? default;
            Color = color ?? default;
            Rect = rect ?? default;
            Elements = elements ?? NoElements;
            Members = members ?? NoMembers;
        }

        /// <summary>不可表示的字段（调用方应跳过）。</summary>
        public static FieldValue Unknown { get; } = new FieldValue(FieldKind.Unknown);

        /// <summary>构造布尔值。</summary>
        public static FieldValue FromBool(bool value) => new FieldValue(FieldKind.Bool, b: value);

        /// <summary>构造 32 位有符号整数。</summary>
        public static FieldValue FromInt32(int value) => new FieldValue(FieldKind.Int32, i: value);

        /// <summary>构造 64 位有符号整数。</summary>
        public static FieldValue FromInt64(long value) => new FieldValue(FieldKind.Int64, i: value);

        /// <summary>构造 32 位无符号整数。</summary>
        public static FieldValue FromUInt32(uint value) => new FieldValue(FieldKind.UInt32, u: value, i: value);

        /// <summary>构造 64 位无符号整数。</summary>
        public static FieldValue FromUInt64(ulong value) => new FieldValue(FieldKind.UInt64, u: value, i: unchecked((long)value));

        /// <summary>构造单精度浮点。</summary>
        public static FieldValue FromFloat(float value) => new FieldValue(FieldKind.Float, d: value);

        /// <summary>构造双精度浮点。</summary>
        public static FieldValue FromDouble(double value) => new FieldValue(FieldKind.Double, d: value);

        /// <summary>构造字符串。</summary>
        public static FieldValue FromString(string value) => new FieldValue(FieldKind.String, str: value ?? "");

        /// <summary>构造资产引用（载荷与字符串相同，只是语义标签不同）。</summary>
        public static FieldValue FromAssetRef(string path) => new FieldValue(FieldKind.AssetRef, str: path ?? "");

        /// <summary>构造向量。</summary>
        public static FieldValue FromVector2(Vector2 value) => new FieldValue(FieldKind.Vector2, vec2: value);

        /// <summary>构造颜色。</summary>
        public static FieldValue FromColor(Color value) => new FieldValue(FieldKind.Color, color: value);

        /// <summary>构造矩形。</summary>
        public static FieldValue FromRect(Rect value) => new FieldValue(FieldKind.Rect, rect: value);

        /// <summary>构造枚举值（底层按 64 位有符号存储，与 C++ 侧 <c>MakeEnum</c> 一致）。</summary>
        public static FieldValue FromEnum(long value) => new FieldValue(FieldKind.Enum, i: value);

        /// <summary>构造组件引用（目标组件 UUID；0 = 空引用）。</summary>
        public static FieldValue FromComponentRef(ulong uuid) =>
            new FieldValue(FieldKind.ComponentRef, u: uuid, i: unchecked((long)uuid));

        /// <summary>构造容器。</summary>
        public static FieldValue FromContainer(IReadOnlyList<FieldValue> elements) =>
            new FieldValue(FieldKind.Container, elements: elements ?? NoElements);

        /// <summary>构造聚合体。</summary>
        public static FieldValue FromStruct(IReadOnlyList<StructField> members) =>
            new FieldValue(FieldKind.Struct, members: members ?? NoMembers);

        /// <summary>是否是整数类（含 <see cref="FieldKind.Bool"/> 与引用）。</summary>
        public bool IsIntegral => Kind switch
        {
            FieldKind.Bool or FieldKind.Int32 or FieldKind.Int64 or
            FieldKind.UInt32 or FieldKind.UInt64 or FieldKind.Enum or FieldKind.ComponentRef => true,
            _ => false,
        };

        /// <summary>是否是浮点类。</summary>
        public bool IsFloating => Kind is FieldKind.Float or FieldKind.Double;

        /// <summary>是否是数值类。</summary>
        public bool IsNumeric => IsIntegral || IsFloating;

        /// <summary>取有符号整数值（<see cref="FieldKind.Bool"/> 取 0/1；浮点截断；非数值返回 0）。</summary>
        public long AsInt64() => Kind switch
        {
            FieldKind.Bool => Bool ? 1L : 0L,
            FieldKind.Float or FieldKind.Double => (long)Double,
            FieldKind.UInt32 or FieldKind.UInt64 => unchecked((long)UInt64),
            _ => Int64,
        };

        /// <summary>取无符号整数值。</summary>
        public ulong AsUInt64() => unchecked((ulong)AsInt64());

        /// <summary>取浮点值（整数提升；非数值返回 0）。</summary>
        public double AsDouble() => IsFloating ? Double : AsInt64();

        /// <summary>按名取聚合体成员（找不到返回 <see langword="null"/>）。</summary>
        public FieldValue? Member(string name)
        {
            if (name is null) return null;
            for (int i = 0; i < Members.Count; ++i)
            {
                if (string.Equals(Members[i].Name, name, StringComparison.Ordinal))
                {
                    return Members[i].Value;
                }
            }

            return null;
        }
    }

    /// <summary>
    /// <see cref="FieldKind.Struct"/> 的一个成员（名字 + 值）。
    /// </summary>
    /// <remarks>
    /// 用「有序列表」而不是字典：序列化顺序必须确定，<c>.scene</c> 的
    /// save → load → save 要逐字节稳定，而 <c>Dictionary</c> 的迭代顺序不保证。
    /// 顺序由类型注册时的成员顺序决定，天然与 <c>TypeInfo::fields</c> 一致。
    /// </remarks>
    public sealed class StructField
    {
        /// <summary>成员名。</summary>
        public string Name { get; }

        /// <summary>成员值。</summary>
        public FieldValue Value { get; }

        /// <summary>构造成员。</summary>
        public StructField(string name, FieldValue value)
        {
            Name = name ?? "";
            Value = value ?? FieldValue.Unknown;
        }

        /// <summary>调试输出。</summary>
        public override string ToString() => $"{Name} = {Value.Kind}";
    }
}
