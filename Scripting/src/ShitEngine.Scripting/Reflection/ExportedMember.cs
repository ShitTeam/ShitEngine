using System;
using ShitEngine;

namespace ShitEngine.Reflection
{
    /// <summary>
    /// 一个被 <see cref="ExportAttribute"/> 标记的成员的完整描述。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 这是托管侧的 <c>FieldInfo</c>：除访问器外，字段与 C++ <c>Shit::FieldInfo</c>
    /// 一一对应（<see cref="Name"/> / <see cref="Kind"/> / <see cref="Meta"/> /
    /// <see cref="ElementKind"/> / <see cref="ElementTypeName"/>）。
    /// 宿主拿到它之后只需做两件事：填 <c>FieldInfo</c> 的字段，
    /// 并把 <see cref="Read"/> / <see cref="Write"/> 装进 <c>read</c> / <c>write</c>。
    /// </para>
    /// <para>
    /// <b><see cref="Name"/> 用 C# 声明名，不做任何变换</b>：序列化契约靠它匹配，
    /// 加转换会让「C++ 侧叫 m_speed、C# 侧叫 Speed」变成两套键，
    /// 迁移时又得写一份映射表——而 <c>.scene</c> 里的键就是 <c>FieldInfo::name</c>。
    /// </para>
    /// </remarks>
    public sealed class ExportedMember
    {
        /// <summary>成员名（C# 声明名，原样使用）。</summary>
        public string Name { get; }

        /// <summary>语义类别（映射后的 <see cref="FieldKind"/>）。</summary>
        public FieldKind Kind { get; }

        /// <summary>元素语义类别（<see cref="FieldKind.Container"/> 时有效）。</summary>
        public FieldKind ElementKind { get; }

        /// <summary>
        /// 容器元素是反射聚合体时的类型名（去命名空间；非聚合体为空）。
        /// </summary>
        /// <remarks>
        /// 必须是<b>裸名</b>，能直接喂给 <c>TypeRegistry::Get</c>——C++ 侧
        /// <c>TypeInfoBuilder::StripNs</c> 也做同样的剥离，两边约定一致。
        /// </remarks>
        public string ElementTypeName { get; }

        /// <summary>
        /// <see cref="FieldKind.ComponentRef"/> 字段的目标类型裸名（其他 kind 为空）。
        /// </summary>
        /// <remarks>
        /// <para>
        /// 对应 C++ <c>FieldInfo::refType</c>：托管侧 <c>ComponentRef&lt;SpriteRenderer&gt;</c>
        /// 的泛型实参 → <c>"SpriteRenderer"</c>。
        /// </para>
        /// <para>
        /// <b>为什么必须有它而不是让宿主自己从 CLR 类型反推。</b>
        /// 检查器的组件引用控件靠 <c>refType</c> 做拖拽校验（沿基类链比名字，
        /// 见 <c>Editor/fieldwidgets.cpp</c> 的 <c>isAssignable</c>）。
        /// 托管字段若不带 refType，那个控件会退化成"接受任何组件"——
        /// 用户能把 <c>AudioSource</c> 拖进 <c>ComponentRef&lt;SpriteRenderer&gt;</c>，
        /// 编译期不报错、运行期 <c>Get()</c> 永远返回 null。
        /// </para>
        /// </remarks>
        public string RefTypeName { get; }

        /// <summary>字段元数据（显示名 / 范围 / 分组 / 只读 / 资产类型…）。</summary>
        public ExportMeta Meta { get; }

        /// <summary>取值委托：<c>(脚本实例) → 值</c>。</summary>
        /// <remarks>宿主把它包成 <c>FieldReadFn</c>（<c>void*</c> → 脚本实例）。</remarks>
        public Func<ScriptBehaviour, FieldValue> Read { get; }

        /// <summary>写值委托：<c>(脚本实例, 值) → 是否成功</c>。</summary>
        /// <remarks>
        /// 返回 <see langword="false"/> 表示类型不兼容、<b>字段内容保持不变</b>——
        /// 与 C++ <c>FieldWriteFn</c> 的契约逐字相同。
        /// </remarks>
        public Func<ScriptBehaviour, FieldValue, bool> Write { get; }

        /// <summary>是否可在检查器里编辑（<see cref="ExportAttribute.ReadOnly"/> 的反面）。</summary>
        public bool IsEditable => !Meta.ReadOnly;

        /// <summary>是否应落盘（只读字段默认不落盘，除非显式 <see cref="ExportAttribute.SerializeAlways"/>）。</summary>
        /// <remarks>
        /// 与 C++ <c>FieldCodec::ShouldSerialize</c> 的判定逐条相同：
        /// <c>readOnly == false</c> → 落盘；否则只有 <c>serializeAlways</c> 才落盘。
        /// </remarks>
        public bool ShouldSerialize => !Meta.ReadOnly || Meta.SerializeAlways;

        /// <summary>构造（由 <see cref="ExportScanner"/> 使用）。</summary>
        public ExportedMember(
            string name,
            FieldKind kind,
            FieldKind elementKind,
            string elementTypeName,
            ExportMeta meta,
            Func<ScriptBehaviour, FieldValue> read,
            Func<ScriptBehaviour, FieldValue, bool> write,
            string refTypeName = "")
        {
            Name = name ?? "";
            Kind = kind;
            ElementKind = elementKind;
            ElementTypeName = elementTypeName ?? "";
            Meta = meta ?? ExportMeta.Empty;
            Read = read ?? throw new ArgumentNullException(nameof(read));
            Write = write ?? throw new ArgumentNullException(nameof(write));
            RefTypeName = refTypeName ?? "";
        }

        /// <summary>调试输出。</summary>
        public override string ToString() => $"{Name}: {Kind}" + (Kind == FieldKind.Container ? $"<{ElementKind}>" : "");
    }

    /// <summary>
    /// 字段元数据的托管对等物 —— 对应 C++ <c>Shit::FieldMeta</c>。
    /// </summary>
    /// <remarks>
    /// 与 <see cref="ExportAttribute"/> 分开的原因：特性是<b>源码里的声明</b>，
    /// 本类型是<b>扫描后的运行时数据</b>。宿主只需要后者（它不必再读特性），
    /// 而 <see cref="ExportAttribute"/> 允许有默认值，把二者混成一个类型会让
    /// 「用户没写 DisplayName」和「DisplayName 是空串」无法区分——
    /// 前者应回退到成员名，后者是用户显式要求空显示名（极少但合法）。
    /// </remarks>
    public sealed class ExportMeta
    {
        /// <summary>显示名（空 = 用成员名）。</summary>
        public string DisplayName { get; }

        /// <summary>悬停提示。</summary>
        public string Tooltip { get; }

        /// <summary>数值下限。</summary>
        public float Min { get; }

        /// <summary>数值上限（与 <see cref="Min"/> 相同表示不限制）。</summary>
        public float Max { get; }

        /// <summary>步长（0 = 控件默认）。</summary>
        public float Step { get; }

        /// <summary>属性面板分组。</summary>
        public string Category { get; }

        /// <summary>检查器是否只读。</summary>
        public bool ReadOnly { get; }

        /// <summary>只读字段是否仍落盘。</summary>
        public bool SerializeAlways { get; }

        /// <summary>显示单位。</summary>
        public string Unit { get; }

        /// <summary>资产类型。</summary>
        public AssetType AssetType { get; }

        /// <summary>是否有数值范围限制（<c>min == max</c> 视为无限制，与 C++ <c>RangeMeta</c> 一致）。</summary>
        public bool HasRange => !Min.Equals(Max);

        /// <summary>全默认的元数据（无特性时的取值）。</summary>
        public static ExportMeta Empty { get; } = new ExportMeta(
            "", "", 0.0f, 0.0f, 0.0f, "", false, false, "", AssetType.None);

        /// <summary>构造。</summary>
        public ExportMeta(
            string displayName,
            string tooltip,
            float min,
            float max,
            float step,
            string category,
            bool readOnly,
            bool serializeAlways,
            string unit,
            AssetType assetType)
        {
            DisplayName = displayName ?? "";
            Tooltip = tooltip ?? "";
            Min = min;
            Max = max;
            Step = step;
            Category = category ?? "";
            ReadOnly = readOnly;
            SerializeAlways = serializeAlways;
            Unit = unit ?? "";
            AssetType = assetType;
        }

        /// <summary>从特性构造。</summary>
        /// <exception cref="ArgumentNullException"><paramref name="attribute"/> 为 <see langword="null"/>。</exception>
        public static ExportMeta From(ExportAttribute attribute)
        {
            ArgumentNullException.ThrowIfNull(attribute);
            return new ExportMeta(
                attribute.DisplayName,
                attribute.Tooltip,
                attribute.Min,
                attribute.Max,
                attribute.Step,
                attribute.Group,
                attribute.ReadOnly,
                attribute.SerializeAlways,
                attribute.Unit,
                attribute.AssetType);
        }

        /// <summary>调试输出。</summary>
        public override string ToString() =>
            string.IsNullOrEmpty(DisplayName) ? "(unnamed)" : DisplayName;
    }
}
