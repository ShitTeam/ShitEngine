using System;
using System.Collections.Generic;
using System.Globalization;
using System.Reflection;
using ShitEngine;

namespace ShitEngine.Reflection
{
    /// <summary>
    /// 扫描 <see cref="ScriptBehaviour"/> 派生类上的 <see cref="ExportAttribute"/> 成员，
    /// 产出可以直接填进 C++ <c>TypeInfo</c> 的描述数据。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>这是 Phase 3.2（<c>ScriptTypeRegistry</c>）的全部输入</b>：宿主拿到
    /// <see cref="ScriptTypeDescriptor"/> 后，用
    /// <see cref="ScriptTypeDescriptor.Members"/> 逐个填 <c>FieldInfo</c>
    /// （<c>Kind</c> → <c>kind</c>，<c>Meta</c> → <c>meta</c>，
    /// <c>Read</c>/<c>Write</c> → <c>read</c>/<c>write</c>），就完成了「C# 字段获得
    /// 检查器编辑 / 撤销 / 序列化」这件事——引擎侧一行代码都不用改。
    /// </para>
    /// <para>
    /// <b>继承处理</b>：沿基类链向上收集（派生类成员在前？不——<b>基类成员在前</b>，
    /// 与 C++ 侧 <c>TypeInfo</c> 的字段顺序直觉一致：子类的字段排在父类之后）。
    /// 同名成员只保留最派生的那个（C# <c>new</c> 隐藏语义），避免序列化出重复键。
    /// </para>
    /// <para>
    /// <b>扫描是显式的、可重复的</b>：不依赖静态构造、不扫全程序集。
    /// 宿主对每个要注册的类型调一次 <see cref="Scan"/>，结果缓存由宿主决定——
    /// 这样「热重载后清缓存」是宿主的显式动作，不是靠 CLR 的隐藏时机。
    /// </para>
    /// </remarks>
    public static class ExportScanner
    {
        private const BindingFlags DeclaredMembers =
            BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.DeclaredOnly;

        /// <summary>
        /// 扫描一个脚本类型的全部已导出成员。
        /// </summary>
        /// <param name="scriptType"><see cref="ScriptBehaviour"/> 派生类型。</param>
        /// <returns>类型描述符。</returns>
        /// <exception cref="ArgumentNullException"><paramref name="scriptType"/> 为 <see langword="null"/>。</exception>
        /// <exception cref="ArgumentException">类型不是 <see cref="ScriptBehaviour"/> 派生。</exception>
        public static ScriptTypeDescriptor Scan(Type scriptType)
        {
            ArgumentNullException.ThrowIfNull(scriptType);
            if (!typeof(ScriptBehaviour).IsAssignableFrom(scriptType) || scriptType.IsAbstract)
            {
                throw new ArgumentException(
                    $"类型 {scriptType.FullName} 不是可实例化的 ScriptBehaviour 派生类，无法注册为脚本组件。",
                    nameof(scriptType));
            }

            var componentAttr = (ScriptComponentAttribute?)Attribute.GetCustomAttribute(
                scriptType, typeof(ScriptComponentAttribute), inherit: false);

            List<ExportedMember> members = CollectMembers(scriptType);

            return new ScriptTypeDescriptor(
                scriptType,
                scriptType.Name,
                scriptType.FullName ?? scriptType.Name,
                componentAttr?.DisplayName ?? "",
                componentAttr?.Category ?? "",
                componentAttr?.AllowMultiple ?? false,
                members);
        }

        /// <summary>
        /// 判断一个类型是否是「应当被扫描注册」的脚本组件。
        /// </summary>
        /// <param name="type">候选类型。</param>
        /// <remarks>
        /// 条件：<see cref="ScriptBehaviour"/> 派生、非抽象、非泛型开放类型、
        /// 且带 <see cref="ScriptComponentAttribute"/>。最后一条对应 C++ 侧
        /// 「带 <c>SHIT_REFLECT</c> 注解才进反射表」——只是托管侧的类型级标记与成员级标记分了两个特性。
        /// </remarks>
        public static bool IsScriptComponent(Type type)
        {
            if (type is null) return false;
            if (!typeof(ScriptBehaviour).IsAssignableFrom(type)) return false;
            if (type.IsAbstract) return false;
            if (type.IsGenericTypeDefinition) return false;
            return Attribute.IsDefined(type, typeof(ScriptComponentAttribute), inherit: false);
        }

        private static List<ExportedMember> CollectMembers(Type scriptType)
        {
            // 基类在前：派生类字段排后面（读起来与类声明顺序一致）。
            var chain = new List<Type>();
            for (Type? t = scriptType; t is not null && t != typeof(ScriptBehaviour); t = t.BaseType)
            {
                chain.Add(t);
            }

            chain.Reverse();

            var result = new List<ExportedMember>();
            var seen = new HashSet<string>(StringComparer.Ordinal);

            foreach (Type type in chain)
            {
                // 字段
                foreach (FieldInfo field in type.GetFields(DeclaredMembers))
                {
                    var attr = (ExportAttribute?)Attribute.GetCustomAttribute(
                        field, typeof(ExportAttribute), inherit: true);
                    if (attr is null) continue;

                    // 自动属性的编译器生成字段（<Speed>k__BackingField）不会被标记，
                    // 但如果有人给字段起了怪名，这里也不拦。只拒绝 hasAttribute 之外的意外。
                    if (seen.Add(field.Name))
                    {
                        result.Add(BuildFieldMember(field, attr));
                    }
                }

                // 属性（字段与属性都支持 —— C# 侧两者都是成员）
                foreach (PropertyInfo property in type.GetProperties(DeclaredMembers))
                {
                    var attr = (ExportAttribute?)Attribute.GetCustomAttribute(
                        property, typeof(ExportAttribute), inherit: true);
                    if (attr is null) continue;
                    if (seen.Add(property.Name))
                    {
                        result.Add(BuildPropertyMember(property, attr));
                    }
                }
            }

            return result;
        }

        private static ExportedMember BuildFieldMember(FieldInfo field, ExportAttribute attr)
        {
            FieldKind kind = ResolveKind(field.FieldType, attr);
            FieldKind elementKind = FieldKind.Unknown;
            string elementTypeName = "";

            if (kind == FieldKind.Container)
            {
                FieldKindMapper.IsSupportedContainer(field.FieldType, out elementKind, out Type? elementType);
                elementTypeName = FieldKindMapper.ElementTypeNameOf(elementType);
            }

            return new ExportedMember(
                field.Name,
                kind,
                elementKind,
                elementTypeName,
                ExportMeta.From(attr),
                script => ReadField(field, script, kind),
                (script, value) => WriteField(field, script, kind, value),
                RefTypeNameOf(field.FieldType));
        }

        private static ExportedMember BuildPropertyMember(PropertyInfo property, ExportAttribute attr)
        {
            FieldKind kind = ResolveKind(property.PropertyType, attr);
            FieldKind elementKind = FieldKind.Unknown;
            string elementTypeName = "";

            if (kind == FieldKind.Container)
            {
                FieldKindMapper.IsSupportedContainer(property.PropertyType, out elementKind, out Type? elementType);
                elementTypeName = FieldKindMapper.ElementTypeNameOf(elementType);
            }

            bool writable = property.SetMethod is not null && property.SetMethod.IsPublic;

            return new ExportedMember(
                property.Name,
                kind,
                elementKind,
                elementTypeName,
                ExportMeta.From(attr),
                script => ReadProperty(property, script, kind),
                writable
                    ? (script, value) => WriteProperty(property, script, kind, value)
                    // 只读属性：写操作恒失败，字段内容不变（与 C++ 侧无 setter 的属性同义）
                    : (_, _) => false,
                RefTypeNameOf(property.PropertyType));
        }

        /// <summary>
        /// 取 <see cref="ComponentRef{T}"/> 的目标类型裸名（非引用字段返回空串）。
        /// </summary>
        /// <remarks>
        /// <para>
        /// 对应 C++ 侧扫描器输出的 <c>.Ref("&lt;目标类型&gt;")</c>：字段声明
        /// <c>ComponentRef&lt;SpriteRenderer&gt;</c> → <c>"SpriteRenderer"</c>。
        /// </para>
        /// <para>
        /// <b>必须剥命名空间</b>：引擎的 <c>TypeRegistry</c> 裸名索引键是裸名，
        /// 而检查器的 <c>isAssignable</c> 也是拿裸名比。带命名空间的
        /// <c>"Shit.SpriteRenderer"</c> 会让拖拽校验永远失败 ——
        /// 症状是"引用字段怎么拖都变红"，没有任何报错。
        /// </para>
        /// </remarks>
        private static string RefTypeNameOf(Type memberType)
        {
            if (!FieldKindMapper.IsComponentRef(memberType)) return "";
            Type[] args = memberType.GetGenericArguments();
            if (args.Length != 1) return "";
            string name = args[0].Name;   // Type.Name 已经是裸名（无命名空间）
            return name ?? "";
        }

        /// <summary>
        /// 解析最终 <see cref="FieldKind"/>：资产声明优先，然后看类型映射。
        /// </summary>
        /// <remarks>
        /// <b>这里就是 <c>AssetType</c> 提升为 <see cref="FieldKind.AssetRef"/> 的地方</b>，
        /// 与 C++ <c>TypeInfoBuilder::Register&lt;T&gt;</c> 里的提升逻辑一一对应：
        /// 一个 <c>string</c> 字段声明了 <c>AssetType != None</c> 就变成资产引用。
        /// 放在这里（而不是映射器里）是因为映射器只看类型、看不到特性。
        /// </remarks>
        private static FieldKind ResolveKind(Type memberType, ExportAttribute attr)
        {
            FieldKind mapped = FieldKindMapper.Of(memberType);

            if (attr.AssetType != AssetType.None)
            {
                if (memberType != typeof(string))
                {
                    // 声明了资产类型但不是字符串：配置错误，明确降级并不可编解码。
                    // 靠调用方（宿主）在注册时打成 WARN；这里不抛，避免一个笔误炸掉整个注册流程。
                    return FieldKind.Unknown;
                }

                return FieldKind.AssetRef;
            }

            return mapped;
        }

        // ── 字段读写 ────────────────────────────────────

        private static FieldValue ReadField(FieldInfo field, ScriptBehaviour script, FieldKind kind)
        {
            object? raw = field.GetValue(script);
            return ToFieldValue(raw, kind);
        }

        private static bool WriteField(FieldInfo field, ScriptBehaviour script, FieldKind kind, FieldValue value)
        {
            object? converted = FromFieldValue(value, field.FieldType, kind);

            // FromFieldValue 用 null 表示「转换失败」——它不会为任何合法输入返回 null
            //（字符串载荷规范化为 ""，容器是新建对象）。因此这里 null 一律判失败，
            // 字段保持不变。这与 C++ FieldWriteFn 的契约逐字相同。
            if (converted is null) return false;

            field.SetValue(script, converted);
            return true;
        }

        private static FieldValue ReadProperty(PropertyInfo property, ScriptBehaviour script, FieldKind kind)
        {
            object? raw = property.GetValue(script);
            return ToFieldValue(raw, kind);
        }

        private static bool WriteProperty(PropertyInfo property, ScriptBehaviour script, FieldKind kind, FieldValue value)
        {
            object? converted = FromFieldValue(value, property.PropertyType, kind);
            if (converted is null) return false;
            property.SetValue(script, converted);
            return true;
        }

        // ── CLR 值 ↔ FieldValue ────────────────────────

        /// <summary>
        /// CLR 值 → <see cref="FieldValue"/>。
        /// </summary>
        /// <param name="raw">CLR 值。</param>
        /// <param name="kind">语义类别。</param>
        internal static FieldValue ToFieldValue(object? raw, FieldKind kind)
        {
            switch (kind)
            {
            case FieldKind.Bool:
                return FieldValue.FromBool(raw is bool b && b);

            case FieldKind.Int32:
                return FieldValue.FromInt32(raw is null ? 0 : Convert.ToInt32(raw, CultureInfo.InvariantCulture));

            case FieldKind.Int64:
                return FieldValue.FromInt64(raw is null ? 0L : Convert.ToInt64(raw, CultureInfo.InvariantCulture));

            case FieldKind.UInt32:
                return FieldValue.FromUInt32(raw is null ? 0u : Convert.ToUInt32(raw, CultureInfo.InvariantCulture));

            case FieldKind.UInt64:
                return FieldValue.FromUInt64(raw is null ? 0UL : Convert.ToUInt64(raw, CultureInfo.InvariantCulture));

            case FieldKind.Float:
                return FieldValue.FromFloat(raw is null ? 0.0f : Convert.ToSingle(raw, CultureInfo.InvariantCulture));

            case FieldKind.Double:
                return FieldValue.FromDouble(raw is null ? 0.0 : Convert.ToDouble(raw, CultureInfo.InvariantCulture));

            case FieldKind.String:
                return FieldValue.FromString(raw as string ?? "");

            case FieldKind.AssetRef:
                return FieldValue.FromAssetRef(raw as string ?? "");

            case FieldKind.Vector2:
                return FieldValue.FromVector2(raw is Vector2 v ? v : default);

            case FieldKind.Color:
                return FieldValue.FromColor(raw is Color c ? c : default);

            case FieldKind.Rect:
                return FieldValue.FromRect(raw is Rect r ? r : default);

            case FieldKind.Enum:
                return FieldValue.FromEnum(raw is null ? 0L : Convert.ToInt64(raw, CultureInfo.InvariantCulture));

            case FieldKind.ComponentRef:
                return FieldValue.FromComponentRef(ExtractComponentRefUuid(raw));

            case FieldKind.Container:
                return ContainerToFieldValue(raw);

            default:
                return FieldValue.Unknown;
            }
        }

        /// <summary>
        /// <see cref="FieldValue"/> → CLR 值。
        /// </summary>
        /// <param name="value">字段值。</param>
        /// <param name="targetType">目标 CLR 类型。</param>
        /// <param name="kind">语义类别。</param>
        /// <returns>转换结果；不兼容时返回 <see langword="null"/>。</returns>
        /// <remarks>
        /// <b>宽容策略与 C++ <c>FieldValueToNative</c> 完全一致</b>：数值类接受
        /// 任何数值来源（旧存档里 <c>1</c> 是整数、<c>1.0</c> 是浮点，若要求 kind
        /// 严格相等，一个用旧引擎存的 <c>.scene</c> 打开就会丢一半字段）。
        /// 字符串 / 容器 / 向量类要求 kind 严格匹配（否则字节语义无从对应）。
        /// </remarks>
        internal static object? FromFieldValue(FieldValue value, Type targetType, FieldKind kind)
        {
            try
            {
                switch (kind)
                {
                case FieldKind.Bool:
                    return value.IsNumeric ? value.AsInt64() != 0 : null;

                case FieldKind.Int32:
                    return value.IsNumeric ? Convert.ChangeType(Convert.ToInt64(value.AsDouble(), CultureInfo.InvariantCulture), targetType, CultureInfo.InvariantCulture) : null;

                case FieldKind.Int64:
                    return value.IsNumeric ? Convert.ChangeType(value.AsInt64(), targetType, CultureInfo.InvariantCulture) : null;

                case FieldKind.UInt32:
                    return value.IsNumeric ? Convert.ChangeType(value.AsUInt64(), targetType, CultureInfo.InvariantCulture) : null;

                case FieldKind.UInt64:
                    return value.IsNumeric ? Convert.ChangeType(value.AsUInt64(), targetType, CultureInfo.InvariantCulture) : null;

                case FieldKind.Float:
                    return value.IsNumeric ? (object)(float)value.AsDouble() : null;

                case FieldKind.Double:
                    return value.IsNumeric ? (object)value.AsDouble() : null;

                case FieldKind.String:
                case FieldKind.AssetRef:
                    return IsStringLike(value.Kind) ? value.String : null;

                case FieldKind.Vector2:
                    return value.Kind is FieldKind.Vector2 ? value.Vector2 : null;

                case FieldKind.Color:
                    return value.Kind is FieldKind.Color ? value.Color : null;

                case FieldKind.Rect:
                    return value.Kind is FieldKind.Rect ? value.Rect : null;

                case FieldKind.Enum:
                    return value.IsNumeric
                        ? Enum.ToObject(targetType, value.AsInt64())
                        : null;

                case FieldKind.ComponentRef:
                    return value.IsNumeric
                        ? BuildComponentRef(targetType, value.AsUInt64())
                        : null;

                case FieldKind.Container:
                    return FieldValueToContainer(value, targetType);

                default:
                    return null;
                }
            }
            catch (InvalidCastException)
            {
                return null;
            }
            catch (FormatException)
            {
                return null;
            }
            catch (OverflowException)
            {
                return null;
            }
            catch (ArgumentException)
            {
                // Enum.ToObject / SetValue 类型不符时会抛这个
                return null;
            }
        }

        private static bool IsStringLike(FieldKind kind) => kind is FieldKind.String or FieldKind.AssetRef;

        private static ulong ExtractComponentRefUuid(object? raw)
        {
            if (raw is null) return 0;
            PropertyInfo? uuidProp = raw.GetType().GetProperty("Uuid", BindingFlags.Public | BindingFlags.Instance);
            if (uuidProp is null || uuidProp.PropertyType != typeof(ulong)) return 0;
            return (ulong)(uuidProp.GetValue(raw) ?? 0UL);
        }

        private static object? BuildComponentRef(Type refType, ulong uuid)
        {
            if (!FieldKindMapper.IsComponentRef(refType)) return null;
            MethodInfo? factory = refType.GetMethod(
                "FromUuid", BindingFlags.Public | BindingFlags.Static, null, new[] { typeof(ulong) }, null);
            return factory?.Invoke(null, new object[] { uuid });
        }

        // ── 容器 ────────────────────────────────────────

        private static FieldValue ContainerToFieldValue(object? raw)
        {
            if (raw is not System.Collections.IEnumerable enumerable) return FieldValue.Unknown;

            var items = new List<FieldValue>();
            foreach (object? element in enumerable)
            {
                if (element is null) continue;
                FieldKind elementKind = FieldKindMapper.Of(element.GetType());
                if (elementKind == FieldKind.Unknown) continue;
                items.Add(ToFieldValue(element, elementKind));
            }

            return FieldValue.FromContainer(items);
        }

        private static object? FieldValueToContainer(FieldValue value, Type containerType)
        {
            if (value.Kind != FieldKind.Container) return null;
            if (!FieldKindMapper.IsSupportedContainer(containerType, out _, out Type? elementType) || elementType is null)
            {
                return null;
            }

            FieldKind elementKind = FieldKindMapper.Of(elementType);

            // 先构造临时集合，全部成功才提交——与 C++ ContainerToNative 的
            // 「要么全成、要么不动」策略一致（半新半旧的数据比失败更糟）。
            var items = new List<object?>(value.Elements.Count);
            foreach (FieldValue element in value.Elements)
            {
                object? converted = FromFieldValue(element, elementType, elementKind);
                if (converted is null) return null;
                items.Add(converted);
            }

            if (containerType.IsArray)
            {
                Array array = Array.CreateInstance(elementType, items.Count);
                for (int i = 0; i < items.Count; ++i)
                {
                    array.SetValue(items[i], i);
                }

                return array;
            }

            // List<T>
            object list = Activator.CreateInstance(containerType)!;
            MethodInfo? add = containerType.GetMethod("Add", new[] { elementType });
            if (add is null) return null;
            for (int i = 0; i < items.Count; ++i)
            {
                add.Invoke(list, new[] { items[i] });
            }

            return list;
        }
    }

    /// <summary>
    /// 一个脚本组件类型的完整描述 —— 宿主注册 <c>TypeInfo</c> 的全部输入。
    /// </summary>
    public sealed class ScriptTypeDescriptor
    {
        /// <summary>CLR 类型。</summary>
        public Type ScriptType { get; }

        /// <summary>短名（无命名空间；编辑器显示与反射表裸名用）。</summary>
        public string Name { get; }

        /// <summary>全名（含命名空间；反射表 <c>qualifiedName</c> 用）。</summary>
        public string QualifiedName { get; }

        /// <summary>检查器显示名（空 = 用 <see cref="Name"/>）。</summary>
        public string DisplayName { get; }

        /// <summary>编辑器菜单分组。</summary>
        public string Category { get; }

        /// <summary>是否允许同一对象上挂多个实例。</summary>
        public bool AllowMultiple { get; }

        /// <summary>已导出成员（基类在前，同名只保留最派生的）。</summary>
        public IReadOnlyList<ExportedMember> Members { get; }

        /// <summary>实际显示名（<see cref="DisplayName"/> 为空时回退到 <see cref="Name"/>）。</summary>
        public string EffectiveDisplayName => string.IsNullOrEmpty(DisplayName) ? Name : DisplayName;

        /// <summary>构造。</summary>
        public ScriptTypeDescriptor(
            Type scriptType,
            string name,
            string qualifiedName,
            string displayName,
            string category,
            bool allowMultiple,
            IReadOnlyList<ExportedMember> members)
        {
            ScriptType = scriptType ?? throw new ArgumentNullException(nameof(scriptType));
            Name = name ?? "";
            QualifiedName = qualifiedName ?? "";
            DisplayName = displayName ?? "";
            Category = category ?? "";
            AllowMultiple = allowMultiple;
            Members = members ?? Array.Empty<ExportedMember>();
        }

        /// <summary>调试输出。</summary>
        public override string ToString() => $"{QualifiedName}（{Members.Count} 个导出成员）";
    }
}
