using System;
using System.Collections.Generic;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 游戏对象句柄 —— 对应 C++ <c>Shit::GameObject</c>。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>句柄语义，不是所有权。</b> 对象实例由 <c>Scene</c> 的
    /// <c>std::unique_ptr&lt;GameObject&gt;</c> 持有，构造只能由 <c>Scene</c> 发起
    /// （C++ 侧构造函数是 private）。托管侧因此<b>没有</b> <c>new GameObject()</c>——
    /// 与 C++ 侧「不能凭空造对象」的约束一致。要新建对象走
    /// <see cref="Scene.CreateGameObject"/>（Phase 3.4 接入编辑器后可用）。
    /// </para>
    /// <para>
    /// <b>句柄可失效。</b> <see cref="Destroy"/> 之后对象被引擎在帧末清理，
    /// 此时 <see cref="IsValid"/> 变假、所有读写退化为中性值。绝不 use-after-free：
    /// 托管侧拿到的永远是整数句柄，不是能解引用的指针。
    /// </para>
    /// </remarks>
    public sealed class GameObject : IEquatable<GameObject>
    {
        /// <summary>空句柄（不指向任何对象；<see cref="IsValid"/> 恒为假）。</summary>
        /// <remarks>
        /// 用共享实例而不是 <see langword="null"/>：脚本里「取一个可能不存在的对象」
        /// 的返回值若能直接链式调用（<c>obj.Position</c> → 零向量），
        /// 就不必在每个调用点判空；真正需要区分的场合用 <see cref="IsValid"/>。
        /// </remarks>
        public static GameObject None { get; } = new GameObject(0);

        /// <summary>不透明句柄值（引擎侧解释；<c>0</c> = 无效）。</summary>
        public ulong Handle { get; }

        /// <summary>用句柄构造。</summary>
        /// <param name="handle">引擎对象句柄；<c>0</c> 表示空。</param>
        public GameObject(ulong handle)
        {
            Handle = handle;
        }

        /// <summary>取父对象；根对象或对象无效时返回 <see cref="None"/>。</summary>
        public GameObject Parent
        {
            get
            {
                if (!IsValid) return None;
                ulong parent = ScriptHost.World.GetParent(Handle);
                return parent == 0 ? None : new GameObject(parent);
            }
        }

        /// <summary>设置父对象（<see langword="null"/> / <see cref="None"/> = 解除父子关系）。</summary>
        public void SetParent(GameObject? parent)
        {
            if (!IsValid) return;
            ScriptHost.World.SetParent(Handle, parent is null ? 0 : parent.Handle);
        }

        /// <summary>子对象列表（快照，添加顺序）。</summary>
        public IReadOnlyList<GameObject> Children =>
            IsValid ? ScriptHost.World.GetChildren(Handle) : Array.Empty<GameObject>();

        /// <summary>对象是否仍然有效（未被销毁）。</summary>
        public bool IsValid => Handle != 0 && ScriptHost.World.IsAlive(Handle);

        /// <summary>名称。</summary>
        public string Name
        {
            get => IsValid ? ScriptHost.World.GetName(Handle) : "";
            set
            {
                if (IsValid) ScriptHost.World.SetName(Handle, value ?? "");
            }
        }

        /// <summary>分类标签。</summary>
        public string Tag
        {
            get => IsValid ? ScriptHost.World.GetTag(Handle) : "";
            set
            {
                if (IsValid) ScriptHost.World.SetTag(Handle, value ?? "");
            }
        }

        /// <summary>自身启用标志（不含父链）。</summary>
        public bool IsActive
        {
            get => IsValid && ScriptHost.World.IsActive(Handle);
            set
            {
                if (IsValid) ScriptHost.World.SetActive(Handle, value);
            }
        }

        /// <summary>层级生效状态：自身与所有祖先都启用（Unity 语义：父失活子随失活）。</summary>
        public bool IsActiveInHierarchy => IsValid && ScriptHost.World.IsActiveInHierarchy(Handle);

        /// <summary>变换组件。对象无 <c>TransformComponent</c> 时抛异常。</summary>
        /// <remarks>
        /// 与 Unity 的 <c>transform</c> 同义。对象必有 Transform 是引擎不变量
        /// （<c>Scene::createGameObject</c> 自动添加），缺了说明场景数据损坏——
        /// 此时抛异常而不是返回 <see langword="null"/>，因为返回 null 会让
        /// 「位置不动」这类症状一路飘到很远的地方才爆。
        /// </remarks>
        /// <exception cref="InvalidOperationException">对象无效或缺少 <c>TransformComponent</c>。</exception>
        public Transform Transform
        {
            get
            {
                Transform? transform = GetComponent<Transform>();
                return transform ?? throw new InvalidOperationException(
                    IsValid
                        ? $"对象 '{Name}' 没有 TransformComponent——场景数据可能已损坏。"
                        : "试图访问已销毁对象的 Transform。");
            }
        }

        /// <summary>位置（转发到 <see cref="Transform"/>；对象无效时为 <see cref="Vector2.Zero"/>）。</summary>
        public Vector2 Position
        {
            get => IsValid ? ScriptHost.World.GetPosition(Handle) : Vector2.Zero;
            set
            {
                if (IsValid) ScriptHost.World.SetPosition(Handle, value);
            }
        }

        /// <summary>缩放（对象无效时为 <see cref="Vector2.One"/>）。</summary>
        public Vector2 Scale
        {
            get => IsValid ? ScriptHost.World.GetScale(Handle) : Vector2.One;
            set
            {
                if (IsValid) ScriptHost.World.SetScale(Handle, value);
            }
        }

        /// <summary>旋转（角度制；对象无效时为 0）。</summary>
        public float Rotation
        {
            get => IsValid ? ScriptHost.World.GetRotation(Handle) : 0.0f;
            set
            {
                if (IsValid) ScriptHost.World.SetRotation(Handle, value);
            }
        }

        /// <summary>取指定类型的组件；不存在返回 <see langword="null"/>。</summary>
        /// <typeparam name="T">组件包装类型。</typeparam>
        /// <remarks>
        /// 名字解析走 <see cref="ComponentTypeNames.Of{T}"/>（特性优先，否则 C# 全名）。
        /// 泛型 <c>new()</c> 约束让包装类必须有无参构造——这是为了避开反射构造的
        /// 每次调用的开销与失败模式，代价只是每条包装类多写一行。
        /// </remarks>
        public T? GetComponent<T>()
            where T : Component, new()
        {
            if (!IsValid) return null;
            ulong uuid = ScriptHost.World.GetComponent(Handle, ComponentTypeNames.Of<T>());
            if (uuid == 0) return null;
            return new T { Uuid = uuid };
        }

        /// <summary>是否持有指定类型的组件。</summary>
        public bool HasComponent<T>()
            where T : Component, new() => GetComponent<T>() is not null;

        /// <summary>添加组件并返回句柄；已存在同类型时返回已有的；失败返回 <see langword="null"/>。</summary>
        /// <typeparam name="T">组件包装类型。</typeparam>
        /// <remarks>
        /// <b>每类型一组件（硬约束）</b>：每个对象每种组件类型至多一个实例，脚本类也算一种类型。
        /// 已持有时返回的句柄与首次添加得到的是同一个（不新建、不替换、不重置字段）；
        /// 要两份同类脚本请建两个对象，或拆成两个脚本类。
        /// </remarks>
        public T? AddComponent<T>()
            where T : Component, new()
        {
            if (!IsValid) return null;
            ulong uuid = ScriptHost.World.AddComponent(Handle, ComponentTypeNames.Of<T>());
            if (uuid == 0) return null;
            return new T { Uuid = uuid };
        }

        /// <summary>移除组件；成功返回 <see langword="true"/>。</summary>
        public bool RemoveComponent<T>()
            where T : Component, new() => IsValid && ScriptHost.World.RemoveComponent(Handle, ComponentTypeNames.Of<T>());

        /// <summary>
        /// 标记销毁（帧末由引擎统一清理）。
        /// </summary>
        /// <remarks>
        /// <b>延迟销毁</b>，与 C++ <c>GameObject::destroy()</c> 一致：标记后对象在本帧
        /// 仍然存在（<see cref="IsValid"/> 为真），引擎在帧末统一清理。级联标记所有子物体。
        /// 这么设计是因为「遍历场景容器时直接删除元素」在本项目里崩过多次
        /// （见 <c>AGENTS.md</c>「不要直接删除元素」）。
        /// </remarks>
        public void Destroy()
        {
            if (IsValid) ScriptHost.World.Destroy(Handle);
        }

        /// <summary>按句柄比较（句柄相同即同一对象）。</summary>
        public static bool operator ==(GameObject? a, GameObject? b) =>
            ReferenceEquals(a, b) || (a is not null && b is not null && a.Handle == b.Handle);

        /// <summary>按句柄比较。</summary>
        public static bool operator !=(GameObject? a, GameObject? b) => !(a == b);

        /// <inheritdoc />
        public bool Equals(GameObject? other) => other is not null && Handle == other.Handle;

        /// <inheritdoc />
        public override bool Equals(object? obj) => obj is GameObject other && Equals(other);

        /// <inheritdoc />
        public override int GetHashCode() => Handle.GetHashCode();

        /// <summary>调试输出。</summary>
        public override string ToString() => IsValid ? $"GameObject({Name})" : "GameObject(invalid)";
    }
}
