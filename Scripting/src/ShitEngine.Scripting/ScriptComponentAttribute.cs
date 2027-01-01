using System;

namespace ShitEngine
{
    /// <summary>
    /// 标记「这个类是脚本组件，可以被引擎实例化并挂到 GameObject 上」。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 语义等价于 C++ 侧的 <c>SHIT_REFLECT(BlackList) + SHIT_REFLECT_BODY(Type)</c> 组合：
    /// 它向引擎声明「我是一个可注册的类型」。区别在于字段可见性——C# 侧是
    /// <b>成员级 opt-in</b>，只有带 <see cref="ExportAttribute"/> 的成员会进反射表；
    /// 本特性只负责「类型」这一层。
    /// </para>
    /// <para>
    /// 不标记 <see cref="ScriptComponentAttribute"/> 的 <see cref="ScriptBehaviour"/>
    /// 子类不会出现在编辑器的「Add Component」菜单里，但仍可被代码 <c>AddComponent&lt;T&gt;()</c> 添加——
    /// 与 Unity 的 <c>[AddComponentMenu]</c> 同一种宽松度。
    /// </para>
    /// <para>
    /// <b>为什么不要求用户自己起类型名</b>：默认用 C# 类型全名（<c>MyGame.Player</c>），
    /// 因为反射表的 <c>qualifiedName</c> 就是命名空间限定名，与 C++ 侧
    /// <c>"MyGame::Player"</c> 的分层一一对应。重命名迁移靠稳定的
    /// <c>typeId</c>（由 <c>TypeRegistry</c> 分配），不靠字符串，所以类改名不会丢数据。
    /// </para>
    /// <para>
    /// <b>每类型一组件（硬约束）</b>：每个脚本类是独立的组件类型，同一对象上至多挂一份。
    /// 已持有该类型时 <c>AddComponent&lt;T&gt;()</c> 返回已有实例而不新建；要两份同类行为
    /// 请建两个对象，或拆成两个脚本类。引擎不提供「同类型多实例」开关——这里曾经有过的
    /// <c>AllowMultiple</c> 从未被引擎实现，已删除以免造成"设了就能挂多份"的误解。
    /// </para>
    /// </remarks>
    [AttributeUsage(AttributeTargets.Class, AllowMultiple = false, Inherited = false)]
    public sealed class ScriptComponentAttribute : Attribute
    {
        /// <summary>
        /// 检查器与「Add Component」菜单里显示的名字。为空时用 C# 类型名（不含命名空间）。
        /// </summary>
        public string DisplayName { get; set; } = "";

        /// <summary>
        /// 组件分组（编辑器菜单里的分类）。为空表示归到默认分组。
        /// </summary>
        public string Category { get; set; } = "";
    }
}
