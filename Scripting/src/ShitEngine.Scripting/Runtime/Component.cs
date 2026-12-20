using System;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 组件句柄 —— 托管侧对引擎组件的引用。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>这不是组件的所有权，只是一个句柄。</b> 组件实例仍由 C++ 侧
    /// <c>GameObject</c> 的 <c>unique_ptr</c> 持有，生命周期由引擎的
    /// <c>onCreate → onAttach → onDetach → onDestroy</c> 驱动。托管侧的
    /// <see cref="ScriptBehaviour"/> 是一个<b>原生代理组件内部的</b>托管对象
    /// （见 <c>ARCHITECTURE_ROADMAP.md</c> §4：代理是 <c>ShitEngine.dll</c> 里的真
    /// C++ 对象，C# 对象由代理内的 <c>GCHandle</c> 持有）——所有权/生命周期/虚派发
    /// 全部沿用现有 C++ 机制，一行为都不改。
    /// </para>
    /// <para>
    /// <b>句柄会失效。</b> 对象销毁 / 组件移除后 <see cref="IsValid"/> 变假，
    /// 访问器返回中性值而不抛异常（<see cref="Owner"/> 例外：它返回一个同样已失效的
    /// <see cref="ShitEngine.GameObject"/>）。这与 C++ <c>ComponentRef&lt;T&gt;::get()</c>
    /// 返回 <c>nullptr</c> 同义：<b>永不悬垂</b>。
    /// </para>
    /// </remarks>
    public class Component
    {
        /// <summary>构造空句柄（供泛型工厂使用；请勿在用户代码里依赖它）。</summary>
        public Component()
        {
        }

        /// <summary>用组件持久 ID 构造。</summary>
        /// <param name="uuid">组件持久 ID（<c>0</c> = 空引用）。</param>
        public Component(ulong uuid)
        {
            Uuid = uuid;
        }

        /// <summary>组件持久 ID（随 <c>.scene</c> 序列化；<c>0</c> = 空引用）。</summary>
        /// <remarks>对应 C++ <c>Component::getUuid()</c>。setter 仅引擎包装层使用。</remarks>
        public ulong Uuid { get; internal set; }

        /// <summary>稳定类型 ID（跨语言身份；<c>0</c> = 未挂载）。</summary>
        /// <remarks>对应 C++ <c>Component::getTypeId()</c>。</remarks>
        public uint TypeId => IsValid ? ScriptHost.World.GetComponentTypeId(Uuid) : 0u;

        /// <summary>组件当前是否有效（对象仍在、组件未被移除）。</summary>
        public bool IsValid => Uuid != 0 && ScriptHost.World.GetComponentOwner(Uuid) != 0;

        /// <summary>所属对象。</summary>
        /// <remarks>
        /// 组件失效时返回一个同样失效的 <see cref="GameObject"/> —— 不返回
        /// <see langword="null"/>，因为脚本里「取 owner」几乎从不判空，
        /// 而空引用异常的堆栈指不到真正的问题；用 <see cref="ShitEngine.GameObject.IsValid"/> 判断。
        /// </remarks>
        public GameObject Owner
        {
            get
            {
                ulong ownerHandle = IsValid ? ScriptHost.World.GetComponentOwner(Uuid) : 0;
                return new GameObject(ownerHandle);
            }
        }

        /// <summary>取所属对象上的另一个组件；不存在返回 <see langword="null"/>。</summary>
        /// <typeparam name="T">组件包装类型。</typeparam>
        public T? GetComponent<T>()
            where T : Component, new()
        {
            return Owner.GetComponent<T>();
        }

        /// <summary>调试输出。</summary>
        public override string ToString() =>
            IsValid ? $"{GetType().Name}(uuid={Uuid})" : $"{GetType().Name}(invalid)";
    }

    /// <summary>
    /// 变换组件 —— 对应 C++ <c>Shit::TransformComponent</c>。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 与其它组件包装类的区别：位置/缩放/旋转是<b>每帧都要读写</b>的高频属性，
    /// 因此 <see cref="ShitEngine.GameObject"/> 直接把这一组转发进来，脚本里写
    /// <c>gameObject.Position</c> 而不必先 <c>GetComponent&lt;Transform&gt;()</c>。
    /// 两条路径落到同一个后端调用，语义完全一致。
    /// </para>
    /// <para>
    /// 这与 Unity 的 <c>transform</c> 属性同义，但不缓存——引擎的组件可能被移除后
    /// 重新添加，缓存句柄会拿到旧实例。每次访问现查是便宜且正确的（O(1) 哈希）。
    /// </para>
    /// </remarks>
    [NativeComponent(BuiltInComponentNames.Transform)]
    public class Transform : Component
    {
        /// <summary>构造空句柄。</summary>
        public Transform()
        {
        }

        /// <summary>用组件持久 ID 构造。</summary>
        public Transform(ulong uuid)
            : base(uuid)
        {
        }

        /// <summary>位置。</summary>
        public Vector2 Position
        {
            get => ScriptHost.World.GetPosition(Owner.Handle);
            set => ScriptHost.World.SetPosition(Owner.Handle, value);
        }

        /// <summary>缩放。</summary>
        public Vector2 Scale
        {
            get => ScriptHost.World.GetScale(Owner.Handle);
            set => ScriptHost.World.SetScale(Owner.Handle, value);
        }

        /// <summary>旋转（角度制）。</summary>
        public float Rotation
        {
            get => ScriptHost.World.GetRotation(Owner.Handle);
            set => ScriptHost.World.SetRotation(Owner.Handle, value);
        }
    }
}
