using System;
using ShitEngine.Reflection;

namespace ShitEngine
{
    /// <summary>
    /// 标记「这个成员参与引擎序列化 / 检查器编辑」。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么是 opt-in（<c>[Export]</c>）而不是 Unity 的 <c>[SerializeField]</c>（opt-out）。</b>
    /// Unity 的 <c>[SerializeField]</c> 语义是「给私有字段破例」——public 字段本来就自动序列化。
    /// 托管侧不能照抄这个语义，因为 C# 对象里有一堆绝不该进反射表的东西：
    /// 自动属性的编译器生成字段（<c>&lt;Speed&gt;k__BackingField</c>）、
    /// <c>GCHandle</c>、缓存字典、委托、事件订阅。默认全导出的结果是
    /// 序列化出一堆没人认识的名字，检查器里也全是垃圾行。Godot 的 <c>[Export]</c>
    /// 就是 opt-in，这里与它一致。
    /// </para>
    /// <para>
    /// <b>字段与属性都支持</b>：反射的 <c>read</c>/<c>write</c> 本来就是委托，
    /// C# 属性天然对应 getter/setter。只支持字段会逼用户写 public 字段，
    /// 而 public 可变字段在 C# 里是不该存在的（见 <c>CA1051</c>）。
    /// </para>
    /// <para>
    /// <b>一个特性覆盖整个 <c>FieldMeta</c></b>，不学 Godot 拆成
    /// <c>ExportRange</c> / <c>ExportGroup</c> / <c>ExportTooltip</c>：
    /// GDScript 的注解能力有限才需要拆，C# 特性有命名参数。
    /// </para>
    /// <example>
    /// <code>
    /// // 最常见：一行标记，检查器显示「速度」
    /// [Export] public float Speed { get; set; } = 200.0f;
    ///
    /// // 带全部元数据（与 C++ 的 SHIT_META 字段一一对应）
    /// [Export(DisplayName = "移动速度", Tooltip = "像素/秒", Min = 0f, Max = 20f,
    ///         Step = 0.1f, Group = "Movement", Unit = "px/s")]
    /// public float MoveSpeed { get; set; }
    ///
    /// // 资产引用：检查器渲染为拖拽控件，命名不再影响行为
    /// [Export(AssetType = AssetType.Texture)] public string FaceImage { get; set; } = "";
    ///
    /// // 只读但仍然落盘（对应 C++ 的 serializeAlways）
    /// [Export(ReadOnly = true, SerializeAlways = true)] public string Carried { get; set; } = "";
    /// </code>
    /// </example>
    /// </remarks>
    [AttributeUsage(
        AttributeTargets.Field | AttributeTargets.Property,
        AllowMultiple = false,
        Inherited = true)]
    public sealed class ExportAttribute : Attribute
    {
        /// <summary>
        /// 属性面板显示名。为空时用成员名。
        /// </summary>
        /// <remarks>
        /// 对应 C++ <c>FieldMeta::displayName</c>。
        /// </remarks>
        public string DisplayName { get; set; } = "";

        /// <summary>
        /// 悬停提示。
        /// </summary>
        /// <remarks>对应 C++ <c>FieldMeta::tooltip</c>。</remarks>
        public string Tooltip { get; set; } = "";

        /// <summary>
        /// 数值下限。<see cref="Min"/> 与 <see cref="Max"/> 同时为 0 表示不限制
        /// （与 C++ <c>RangeMeta</c> 的「min == max 即不限制」约定一致）。
        /// </summary>
        /// <remarks>对应 C++ <c>FieldMeta::range.min</c>。</remarks>
        public float Min { get; set; }

        /// <summary>数值上限；与 <see cref="Min"/> 相同表示不限制。</summary>
        /// <remarks>对应 C++ <c>FieldMeta::range.max</c>。</remarks>
        public float Max { get; set; }

        /// <summary>
        /// 步长（拖拽 / SpinBox 的增量）。0 表示用控件默认值。
        /// </summary>
        /// <remarks>对应 C++ <c>FieldMeta::step</c>。</remarks>
        public float Step { get; set; }

        /// <summary>
        /// 属性面板分组标题。
        /// </summary>
        /// <remarks>对应 C++ <c>FieldMeta::category</c>。</remarks>
        public string Group { get; set; } = "";

        /// <summary>
        /// 检查器是否只读。
        /// </summary>
        /// <remarks>
        /// 对应 C++ <c>FieldMeta::readOnly</c>。注意它的语义是「编辑器是否可编辑」，
        /// <b>不是</b>「是否落盘」——只读但仍需保存的字段要同时置 <see cref="SerializeAlways"/>。
        /// </remarks>
        public bool ReadOnly { get; set; }

        /// <summary>
        /// 只读字段是否仍然序列化。
        /// </summary>
        /// <remarks>
        /// 对应 C++ <c>FieldMeta::serializeAlways</c>。存在的理由与 C++ 侧完全相同：
        /// 有些字段是序列化载体（例如运行时缓存、只读统计），编辑器不该让人改，
        /// 但值必须跟着 <c>.scene</c> 走。
        /// </remarks>
        public bool SerializeAlways { get; set; }

        /// <summary>
        /// 显示单位（如 <c>"px"</c>、<c>"m/s"</c>）。
        /// </summary>
        /// <remarks>对应 C++ <c>FieldMeta::unit</c>。</remarks>
        public string Unit { get; set; } = "";

        /// <summary>
        /// 资产类型。非 <see cref="Reflection.AssetType.None"/> 时本成员按
        /// <see cref="FieldKind.AssetRef"/> 处理（值仍是字符串路径）。
        /// </summary>
        /// <remarks>
        /// 对应 C++ <c>FieldMeta::assetType</c>。这是「声明优先于命名」的落地方式：
        /// 引擎据此枚举全部资产引用（导出收集依赖），不必再遍历字符串猜。
        /// </remarks>
        public AssetType AssetType { get; set; } = AssetType.None;
    }
}
