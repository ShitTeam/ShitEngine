namespace ShitEngine.Reflection
{
    /// <summary>
    /// 字段语义类别 —— C++ <c>Shit::FieldKind</c> 的托管镜像。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>此枚举是跨语言的二进制契约，数值必须与 C++ 侧逐项相等。</b>
    /// C++ 定义在 <c>Engine/include/ShitEngine/Reflection/FieldKind.h</c>，
    /// 托管宿主把 <see cref="ExportedMember.Kind"/> 原样填进 <c>FieldInfo::kind</c>
    /// （<c>static_cast&lt;FieldKind&gt;(int)</c>），错一位就是「检查器把字符串当布尔显示、
    /// 序列化按 4 字节写 24 字节的 std::string」这类内存破坏级事故。
    /// 单元测试 <c>FieldKindTests</c> 逐个钉死数值，改 C++ 枚举时它会立刻红。
    /// </para>
    /// <para>
    /// 为什么需要它（而不是让托管侧自己造一套类型系统）：C++ 侧的
    /// <c>FieldKind</c> 是「语义类别而非语言类型」——<see cref="Float"/> 同时概括
    /// C++ 的 <c>float</c> 与 C# 的 <c>float</c>。序列化（<c>FieldCodec</c>）、
    /// 检查器控件注册表（<c>fieldwidgets</c>）、撤销栈只认这个枚举，
    /// 于是 C# 字段自动获得全部三项能力，一行 C++ 代码都不用写。
    /// </para>
    /// </remarks>
    public enum FieldKind : byte
    {
        /// <summary>不可编解码（指针 / 不透明结构体 / 托管侧未声明 <c>[Export]</c>）——一律跳过，不冒险读写。</summary>
        Unknown = 0,

        /// <summary>布尔。</summary>
        Bool = 1,

        /// <summary>32 位有符号整数。</summary>
        Int32 = 2,

        /// <summary>64 位有符号整数。</summary>
        Int64 = 3,

        /// <summary>32 位无符号整数。</summary>
        UInt32 = 4,

        /// <summary>64 位无符号整数。</summary>
        UInt64 = 5,

        /// <summary>单精度浮点。</summary>
        Float = 6,

        /// <summary>双精度浮点。</summary>
        Double = 7,

        /// <summary>字符串。</summary>
        String = 8,

        /// <summary>二维向量（8 字节）。</summary>
        Vector2 = 9,

        /// <summary>RGBA 颜色（4 字节）。</summary>
        Color = 10,

        /// <summary>矩形（16 字节）。</summary>
        Rect = 11,

        /// <summary>枚举；底层按 4 字节整数处理，常量表在 <c>TypeInfo::enumValues</c>。</summary>
        Enum = 12,

        /// <summary>组件引用；值 = 目标组件的持久 UUID（8 字节）。</summary>
        ComponentRef = 13,

        /// <summary>
        /// 资产引用。值形状与 <see cref="String"/> 完全相同（今天存路径）；
        /// <see cref="ExportAttribute.AssetType"/> 非 <see cref="AssetType.None"/> 时启用。
        /// </summary>
        AssetRef = 14,

        /// <summary>容器（<c>std::vector&lt;T&gt;</c> / <c>T[]</c> / <c>List&lt;T&gt;</c>）；值 = 元素列表。</summary>
        Container = 15,

        /// <summary>可序列化聚合；值 = 成员列表。托管侧只作为容器元素出现。</summary>
        Struct = 16,
    }
}
