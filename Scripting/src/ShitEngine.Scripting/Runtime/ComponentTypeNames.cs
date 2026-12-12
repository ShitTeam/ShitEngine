using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 声明一个托管包装类对应的**引擎原生组件类型名**。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 引擎的组件身份是稳定的 <c>typeId</c>，但托管侧只能按名查找——字符串是
    /// 唯一的跨语言入口，因为 C# 侧拿不到 C++ 的 <c>type_info</c>。
    /// 于是包装类型必须显式声明「我对应哪个引擎类型」，不能靠命名约定猜：
    /// <c>Camera</c> 对应 <c>CameraComponent</c>，猜不出来；而
    /// <c>SpriteRenderer</c> 恰好同名，猜得出来——**恰好猜中比猜错更危险**，
    /// 因为改个类名就静默失效。
    /// </para>
    /// <para>
    /// 与 C++ <c>ComponentRef&lt;T&gt;</c> 的关系：那边靠模板 + <c>dynamic_cast</c>
    /// 做类型校验，托管侧靠本特性里写的名字 + 引擎侧的基类链校验，语义一致。
    /// </para>
    /// </remarks>
    [AttributeUsage(AttributeTargets.Class, AllowMultiple = false, Inherited = false)]
    public sealed class NativeComponentAttribute : Attribute
    {
        /// <summary>引擎原生组件的裸类型名（无命名空间，如 <c>"CameraComponent"</c>）。</summary>
        public string TypeName { get; }

        /// <summary>构造。</summary>
        public NativeComponentAttribute(string typeName)
        {
            TypeName = typeName ?? "";
        }
    }

    /// <summary>
    /// 托管组件类型的名字解析表 —— <see cref="GameObject.GetComponent{T}"/> 的唯一入口。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 两条来源，优先级从高到低：
    /// <list type="number">
    /// <item><see cref="NativeComponentAttribute"/> 显式声明（引擎内建组件的包装类）。</item>
    /// <item>C# 类型全名（<see cref="Type.FullName"/>，如 <c>MyGame.Player</c>）——
    /// 脚本组件的名字就是它注册进引擎反射表时用的 <c>qualifiedName</c>。</item>
    /// </list>
    /// </para>
    /// <para>
    /// 名字缓存按 <see cref="Type"/> 做键，用 <see cref="ConcurrentDictionary{TKey,TValue}"/>
    /// 而不是 <c>Dictionary</c>：单线程引擎用不到并发，但「缓存字典被两个线程同时写」
    /// 崩掉过一次的项目不该再赌第二次（成本只是一个字典的选择）。
    /// </para>
    /// </remarks>
    public static class ComponentTypeNames
    {
        private static readonly ConcurrentDictionary<Type, string> s_cache = new ConcurrentDictionary<Type, string>();

        /// <summary>取托管类型对应的引擎类型名。</summary>
        /// <exception cref="ArgumentNullException"><paramref name="type"/> 为 <see langword="null"/>。</exception>
        public static string Of(Type type)
        {
            ArgumentNullException.ThrowIfNull(type);
            return s_cache.GetOrAdd(type, static t =>
            {
                var attr = (NativeComponentAttribute?)Attribute.GetCustomAttribute(t, typeof(NativeComponentAttribute));
                if (attr is not null && attr.TypeName.Length > 0)
                {
                    return attr.TypeName;
                }

                // 脚本组件的引擎侧注册名就是 C# 全名（含命名空间）。
                return t.FullName ?? t.Name;
            });
        }

        /// <summary>取托管类型对应的引擎类型名。</summary>
        /// <typeparam name="T">组件包装类型。</typeparam>
        public static string Of<T>() => Of(typeof(T));
    }

    /// <summary>
    /// 引擎内建组件的名字常量 —— 与 C++ <c>TypeRegistry</c> 里注册的裸名逐字一致。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 这里集中列出的目的是<b>让名字只出现一次</b>。引擎侧改名（<c>TypeInfo::name</c>）
    /// 时，编译期不会报错，运行期表现为「组件找不到」——所以名字必须集中在一处，
    /// 且有单元测试钉住（<c>ComponentTypeNamesTests</c> 检查每个常量的拼写与
    /// C++ <c>.gen.h</c> 的注册名一致）。
    /// </para>
    /// <para>
    /// 与 C++ 的对照：这些名字就是 <c>Engine/generated/reflection/*.gen.h</c> 里
    /// <c>ReflectType("&lt;名字&gt;", ...)</c> 的第一个参数。
    /// </para>
    /// </remarks>
    public static class BuiltInComponentNames
    {
        /// <summary><c>Shit::TransformComponent</c>。</summary>
        public const string Transform = "TransformComponent";

        /// <summary><c>Shit::CameraComponent</c>。</summary>
        public const string Camera = "CameraComponent";

        /// <summary><c>Shit::RendererComponent</c>（渲染基类）。</summary>
        public const string Renderer = "RendererComponent";

        /// <summary><c>Shit::SpriteRenderer</c>。</summary>
        public const string SpriteRenderer = "SpriteRenderer";

        /// <summary><c>Shit::AudioSource</c>。</summary>
        public const string AudioSource = "AudioSource";

        /// <summary><c>Shit::AnimationComponent</c>。</summary>
        public const string Animation = "AnimationComponent";

        /// <summary><c>Shit::Animator</c>。</summary>
        public const string Animator = "Animator";

        /// <summary><c>Shit::Tilemap</c>。</summary>
        public const string Tilemap = "Tilemap";

        /// <summary><c>Shit::RigidBody2D</c>。</summary>
        public const string RigidBody2D = "RigidBody2D";

        /// <summary><c>Shit::BoxCollider2D</c>。</summary>
        public const string BoxCollider2D = "BoxCollider2D";

        /// <summary><c>Shit::CircleCollider2D</c>。</summary>
        public const string CircleCollider2D = "CircleCollider2D";

        /// <summary><c>Shit::Joint2D</c>。</summary>
        public const string Joint2D = "Joint2D";

        /// <summary><c>Shit::UICanvas</c>。</summary>
        public const string UiCanvas = "UICanvas";

        /// <summary><c>Shit::UIImage</c>。</summary>
        public const string UiImage = "UIImage";

        /// <summary><c>Shit::UIText</c>。</summary>
        public const string UiText = "UIText";

        /// <summary><c>Shit::UIButton</c>。</summary>
        public const string UiButton = "UIButton";

        /// <summary><c>Shit::UITextInput</c>。</summary>
        public const string UiTextInput = "UITextInput";

        /// <summary><c>Shit::UITextArea</c>。</summary>
        public const string UiTextArea = "UITextArea";

        /// <summary><c>Shit::UITextBox</c>。</summary>
        public const string UiTextBox = "UITextBox";

        /// <summary><c>Shit::UITransform</c>。</summary>
        public const string UiTransform = "UITransform";

        /// <summary>全部内建组件名（供测试/诊断遍历）。</summary>
        public static IReadOnlyList<string> All { get; } = new[]
        {
            Transform, Camera, Renderer, SpriteRenderer, AudioSource, Animation, Animator, Tilemap,
            RigidBody2D, BoxCollider2D, CircleCollider2D, Joint2D,
            UiCanvas, UiImage, UiText, UiButton, UiTextInput, UiTextArea, UiTextBox, UiTransform,
        };
    }
}
