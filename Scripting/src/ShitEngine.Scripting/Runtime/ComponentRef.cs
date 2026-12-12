using System;

namespace ShitEngine
{
    /// <summary>
    /// 可序列化的组件引用 —— 对应 C++ <c>Shit::ComponentRef&lt;T&gt;</c>。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 字段里只存目标组件的持久 <b>UUID</b>（64 位，随 <c>.scene</c> 落盘），
    /// <see cref="Get"/> 时经引擎的 uuid → 组件索引懒解析。目标被移除 / 对象被销毁后
    /// <see cref="Get"/> 返回 <see langword="null"/> —— <b>永不悬垂</b>。
    /// </para>
    /// <para>
    /// 与 <c>WeakComponentRef</c>（会话期弱引用，不入库）的区别和 C++ 侧完全相同：
    /// 本类型是<b>持久引用</b>，序列化后重开场景仍有效。
    /// </para>
    /// <para>
    /// <b>约束：引用仅限同一场景</b>（UUID 索引挂在 <c>Scene</c> 上），跨场景解析为 null。
    /// </para>
    /// <para>
    /// 反射侧识别：<c>FieldKindMapper</c> 按泛型定义判定本类型，
    /// <c>ExportScanner</c> 把值读写成 <c>FieldKind::ComponentRef</c> 的 8 字节 UUID，
    /// 与 C++ <c>ComponentRef&lt;T&gt;</c> 字段的落盘形状完全一致。
    /// </para>
    /// </remarks>
    /// <typeparam name="T">目标组件的托管包装类型。</typeparam>
    public readonly struct ComponentRef<T> : IEquatable<ComponentRef<T>>
        where T : Component, new()
    {
        private readonly ulong _uuid;

        private ComponentRef(ulong uuid)
        {
            _uuid = uuid;
        }

        /// <summary>空引用。</summary>
        public static ComponentRef<T> Empty => default;

        /// <summary>目标组件 UUID（<c>0</c> = 空引用；序列化/编辑器用）。</summary>
        public ulong Uuid => _uuid;

        /// <summary>该引用是否有值（<b>不</b>校验目标是否仍存活）。</summary>
        public bool HasValue => _uuid != 0;

        /// <summary>
        /// 解析引用。目标已移除 / 对象已销毁 / 类型不符 / 跨场景时返回 <see langword="null"/>。
        /// </summary>
        /// <remarks>
        /// 类型校验走「问引擎要类型名，与 <see cref="ComponentTypeNames.Of{T}"/> 比对」——
        /// 与 C++ <c>ComponentRef&lt;T&gt;::get()</c> 的 <c>dynamic_cast&lt;T*&gt;</c> 同义。
        /// 包装对象由托管侧构造，后端只提供身份（它不知道 C# 包装类的存在）。
        /// </remarks>
        public T? Get()
        {
            if (_uuid == 0) return null;

            string actual = ScriptHost.World.GetComponentTypeName(_uuid);
            if (actual.Length == 0) return null;

            string expected = ComponentTypeNames.Of<T>();
            if (!string.Equals(actual, expected, StringComparison.Ordinal)) return null;

            // new() 约束保证包装类有无参构造（T 由 ComponentRef<T> 的约束保证是 Component 派生）
            return new T { Uuid = _uuid };
        }

        /// <summary>引用当前是否有效（能解析出目标）。</summary>
        public bool IsValid => Get() is not null;

        /// <summary>用目标组件构造引用。</summary>
        /// <param name="component">目标组件；<see langword="null"/> 表示空引用。</param>
        public static ComponentRef<T> From(T? component) =>
            new ComponentRef<T>(component is null ? 0UL : component.Uuid);

        /// <summary>用裸 UUID 构造引用（序列化恢复 / 编辑器拖拽用）。</summary>
        /// <param name="uuid">目标组件 UUID；<c>0</c> 表示空引用。</param>
        public static ComponentRef<T> FromUuid(ulong uuid) => new ComponentRef<T>(uuid);

        /// <summary>值相等（按 UUID 比较，<b>不解析</b>目标）。</summary>
        public static bool operator ==(ComponentRef<T> a, ComponentRef<T> b) => a._uuid == b._uuid;

        /// <summary>值不等。</summary>
        public static bool operator !=(ComponentRef<T> a, ComponentRef<T> b) => !(a == b);

        /// <inheritdoc />
        public bool Equals(ComponentRef<T> other) => _uuid == other._uuid;

        /// <inheritdoc />
        public override bool Equals(object? obj) => obj is ComponentRef<T> other && Equals(other);

        /// <inheritdoc />
        public override int GetHashCode() => _uuid.GetHashCode();

        /// <summary>调试输出。</summary>
        public override string ToString() =>
            _uuid == 0 ? $"{typeof(T).Name}Ref(empty)" : $"{typeof(T).Name}Ref(uuid={_uuid})";
    }
}
