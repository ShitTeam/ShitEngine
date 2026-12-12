using System;
using System.Collections.Generic;
using System.Reflection;
using ShitEngine;

namespace ShitEngine.Reflection
{
    /// <summary>
    /// 把 <see cref="System.Type"/> 映射到 <see cref="FieldKind"/> —— 跨语言类型的<b>唯一</b>映射表。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 与 C++ 侧 <c>FieldKindOf&lt;T&gt;()</c> 逐条对齐（<c>FieldKind.h</c>）。
    /// 顺序有讲究，与 C++ 侧同样的坑：
    /// </para>
    /// <list type="number">
    /// <item><c>bool</c> 必须在通用整型之前（C# 的 <c>bool</c> 不是 <c>byte</c>，
    /// 但 `Convert` 家族会把它当数字，先判掉更稳）。</item>
    /// <item><c>enum</c> 必须在整型之前——<c>enum</c> 的底层类型是整型，
    /// <c>IsIntegral</c> 会命中。</item>
    /// <item><c>string</c> 必须在 <c>IEnumerable</c> 之前——<c>string</c> 是
    /// <c>IEnumerable&lt;char&gt;</c>，先判容器会把字符串当数组序列化。</item>
    /// </list>
    /// <para>
    /// <b>落到 <see cref="FieldKind.Unknown"/> 的类型一律不导出</b>（检查器只读展示、
    /// 不序列化），与 C++ 侧「不透明类型降级 Unknown」的行为完全相同。
    /// 这比「尽力而为地猜一个宽度」安全得多：C++ 侧踩过
    /// <c>AUDIT.md</c> S3（类型名退化后按 4 字节读写 24 字节的 <c>std::vector</c>）。
    /// </para>
    /// </remarks>
    public static class FieldKindMapper
    {
        /// <summary>
        /// 取一个 CLR 类型对应的 <see cref="FieldKind"/>。
        /// </summary>
        /// <param name="type">成员类型。</param>
        /// <returns>语义类别；不可编解码时返回 <see cref="FieldKind.Unknown"/>。</returns>
        /// <exception cref="ArgumentNullException"><paramref name="type"/> 为 <see langword="null"/>。</exception>
        public static FieldKind Of(Type type)
        {
            ArgumentNullException.ThrowIfNull(type);

            // Nullable<T> 拆掉包装：`int?` 与 `int` 落盘形状相同（缺值就是没写这个键）。
            // 但当前刻意**不支持**可空值类型导出——「没有值」在 FieldValue 里没有表示，
            // 支持它等于要引入第三种状态（有值/无值/默认值），而 C++ 侧没有对应物。
            if (Nullable.GetUnderlyingType(type) is not null) return FieldKind.Unknown;

            if (type == typeof(bool)) return FieldKind.Bool;
            if (type.IsEnum) return FieldKind.Enum;
            if (type == typeof(string)) return FieldKind.String;
            if (type == typeof(float)) return FieldKind.Float;
            if (type == typeof(double)) return FieldKind.Double;
            if (type == typeof(Vector2)) return FieldKind.Vector2;
            if (type == typeof(Color)) return FieldKind.Color;
            if (type == typeof(Rect)) return FieldKind.Rect;

            if (type == typeof(sbyte) || type == typeof(short) || type == typeof(int))
            {
                return FieldKind.Int32;
            }

            if (type == typeof(long)) return FieldKind.Int64;
            if (type == typeof(byte) || type == typeof(ushort) || type == typeof(uint)) return FieldKind.UInt32;
            if (type == typeof(ulong)) return FieldKind.UInt64;
            if (type == typeof(char)) return FieldKind.Int32;

            if (IsComponentRef(type)) return FieldKind.ComponentRef;

            if (IsSupportedContainer(type, out FieldKind elementKind, out _))
            {
                return elementKind == FieldKind.Unknown ? FieldKind.Unknown : FieldKind.Container;
            }

            // ScriptBehaviour 子类不是「可编解码的值」——它是组件引用语义。
            // 写成引用字段时必须走 ComponentRef<T>，不能裸写 `Player player`：
            // 裸字段会让对象图变成强引用，销毁顺序一变就是 UAF。
            return FieldKind.Unknown;
        }

        /// <summary>是否是 <see cref="ComponentRef{T}"/>。</summary>
        public static bool IsComponentRef(Type type) =>
            type.IsGenericType && type.GetGenericTypeDefinition() == typeof(ComponentRef<>);

        /// <summary>
        /// 是否是受支持的容器，并给出元素描述。
        /// </summary>
        /// <param name="type">候选类型。</param>
        /// <param name="elementKind">元素语义类别。</param>
        /// <param name="elementType">元素 CLR 类型。</param>
        /// <returns>是受支持的容器返回 <see langword="true"/>。</returns>
        /// <remarks>
        /// <para>
        /// 支持 <c>T[]</c> 与 <c>System.Collections.Generic.List&lt;T&gt;</c>——
        /// 两者对应 C++ 侧同一个 <c>std::vector&lt;T&gt;</c>。不支持
        /// <c>IList&lt;T&gt;</c> 接口：写回时要真构造对象，接口类型不知道该 new 什么。
        /// </para>
        /// <para>
        /// <b>直接嵌套容器（<c>T[][]</c> / <c>List&lt;List&lt;T&gt;&gt;</c>）不支持</b>，
        /// 与 C++ 侧完全一致（<c>FieldKindOf</c> 里 <c>vector&lt;vector&lt;T&gt;&gt;</c> 降为 Unknown）。
        /// 理由也一样：字段只带一层元素描述符，嵌套需要把描述符变成递归结构，
        /// 而半支持比不支持更危险——会静默丢数据（能读出来、写不回去）。
        /// </para>
        /// </remarks>
        public static bool IsSupportedContainer(Type type, out FieldKind elementKind, out Type? elementType)
        {
            ArgumentNullException.ThrowIfNull(type);
            elementKind = FieldKind.Unknown;
            elementType = null;

            if (type.IsArray)
            {
                if (type.GetArrayRank() != 1) return false;
                elementType = type.GetElementType();
            }
            else if (type.IsGenericType && type.GetGenericTypeDefinition() == typeof(List<>))
            {
                elementType = type.GetGenericArguments()[0];
            }
            else
            {
                return false;
            }

            if (elementType is null) return false;

            // 直接嵌套：拒绝（与 C++ 侧同一取舍）
            if (elementType.IsArray) return false;
            if (elementType.IsGenericType && elementType.GetGenericTypeDefinition() == typeof(List<>)) return false;

            elementKind = Of(elementType);
            return elementKind != FieldKind.Unknown;
        }

        /// <summary>取字段元数据里应当记录的元素类型名（聚合体元素时非空）。</summary>
        /// <param name="elementType">元素 CLR 类型。</param>
        /// <remarks>
        /// 只对 <see cref="ScriptBehaviour"/> 派生类返回非空——那时元素是「反射聚合体」，
        /// 需要名字去 <c>TypeRegistry</c> 查成员列表。标量元素（<c>int</c> / <c>string</c>）
        /// 的 <see cref="FieldKind"/> 已经完整描述了自己，不需要名字。
        /// </remarks>
        public static string ElementTypeNameOf(Type? elementType)
        {
            if (elementType is null) return "";
            if (!typeof(ScriptBehaviour).IsAssignableFrom(elementType)) return "";

            // 与 C++ 侧 StripNs 的约定一致：裸名（无命名空间）才能被 TypeRegistry::Get 解析。
            return elementType.Name;
        }
    }
}
