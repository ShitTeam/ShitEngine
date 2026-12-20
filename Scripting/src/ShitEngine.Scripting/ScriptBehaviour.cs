using System;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 脚本行为基类 —— 对应 C++ <c>Shit::Behavior</c>，是写游戏逻辑的入口。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>继承链</b>：<c>Behavior → Component</c>（C++ 侧）。托管侧刻意让
    /// <see cref="ScriptBehaviour"/> 继承 <see cref="Component"/>，于是脚本组件能在
    /// <see cref="GameObject.GetComponent{T}"/> 里与引擎内建组件走同一条路——
    /// 这正是 C++ 侧 <c>BehaviorSystem</c> 只认 <c>Behavior*</c> 的托管对等物。
    /// </para>
    /// <para>
    /// <b>生命周期钩子（命名与 C++ 完全一致）</b>：
    /// <code>
    /// onCreate → onAttach → onStart → (固定步)onFixedUpdate / (每帧)onUpdate → onDetach → onDestroy
    /// </code>
    /// 托管侧只是把 C++ 的 <c>camelCase</c> 换成 C# 的 <c>PascalCase</c>
    /// （<c>onUpdate</c> → <see cref="OnUpdate"/>），<b>语义与调用时机一字不改</b>。
    /// 这是刻意与 Unity 保持距离的地方：Unity 叫 <c>Update</c>、Godot 叫 <c>_process</c>，
    /// 而我们已经有 C++ 的 <c>onUpdate</c>，再引进第三个名字只会让人反复查文档。
    /// </para>
    /// <para>
    /// <b>不要在这些钩子里调 <c>async</c>/<c>Task</c></b>：引擎是全同步单线程模型
    /// （<c>AUDIT.md</c> §2.10），任何托管回调都只在主线程执行。这不是限制，
    /// 是全引擎（渲染 / 物理 / 场景增删的延迟队列）都依赖的前提。
    /// </para>
    /// <para>
    /// <b>异常隔离</b>：所有钩子都由 <see cref="ScriptDispatcher"/> 包裹，
    /// 脚本抛出的异常<b>不会</b>穿透到引擎（跨 P/Invoke 边界抛异常 = 进程崩溃），
    /// 而是转成一条带完整堆栈的 <c>ST_CORE_ERROR</c> 日志。
    /// 同一个脚本连续抛错超过阈值后会被自动禁用，避免每帧刷屏（见
    /// <see cref="ScriptDispatcher.MaxConsecutiveFailures"/>）。
    /// </para>
    /// </remarks>
    /// <example>
    /// <code>
    /// using ShitEngine;
    ///
    /// namespace MyGame
    /// {
    ///     [ScriptComponent(DisplayName = "玩家")]
    ///     public sealed class Player : ScriptBehaviour
    ///     {
    ///         [Export(DisplayName = "移动速度", Min = 0f, Max = 1000f, Step = 10f, Unit = "px/s")]
    ///         public float Speed { get; set; } = 200.0f;
    ///
    ///         [Export(DisplayName = "跳跃力度")] public float JumpForce { get; set; } = 420.0f;
    ///
    ///         private float _verticalSpeed;
    ///
    ///         public override void OnStart()
    ///         {
    ///             Debug.LogInfo($"玩家就绪，速度 {Speed}");
    ///         }
    ///
    ///         public override void OnUpdate()
    ///         {
    ///             // 输入是「每渲染帧一次」的东西，放 OnUpdate
    ///             float horizontal = Input.GetAxis("Horizontal");
    ///             Position += new Vector2(horizontal * Speed * Time.DeltaTime, 0f);
    ///         }
    ///
    ///         public override void OnFixedUpdate(float fixedDeltaTime)
    ///         {
    ///             // 任何按时间累积的量放固定步：帧率无关
    ///             _verticalSpeed -= 980.0f * fixedDeltaTime;
    ///             Position += new Vector2(0f, _verticalSpeed * fixedDeltaTime);
    ///         }
    ///
    ///         public override void OnCollisionEnter(GameObject other)
    ///         {
    ///             if (other.Tag == "Ground") _verticalSpeed = 0.0f;
    ///         }
    ///     }
    /// }
    /// </code>
    /// </example>
    public abstract class ScriptBehaviour : Component
    {
        /// <summary>本脚本所属对象（与 <see cref="Component.Owner"/> 同义，便捷属性）。</summary>
        public GameObject GameObject => Owner;

        /// <summary>本脚本的变换组件（转发 <see cref="ShitEngine.GameObject.Transform"/>）。</summary>
        public Transform Transform => Owner.Transform;

        /// <summary>位置（转发 <see cref="Transform"/>）。</summary>
        public Vector2 Position
        {
            get => Owner.Position;
            set => Owner.Position = value;
        }

        /// <summary>缩放（转发 <see cref="Transform"/>）。</summary>
        public Vector2 Scale
        {
            get => Owner.Scale;
            set => Owner.Scale = value;
        }

        /// <summary>旋转（角度制，转发 <see cref="Transform"/>）。</summary>
        public float Rotation
        {
            get => Owner.Rotation;
            set => Owner.Rotation = value;
        }

        /// <summary>本脚本是否已执行过 <see cref="OnStart"/>。</summary>
        /// <remarks>对应 C++ <c>Behavior::isStarted()</c>。引擎侧维护，脚本只读。</remarks>
        public bool IsStarted { get; internal set; }

        /// <summary>
        /// 宿主是否已禁用本脚本（连续抛错超过阈值时由 <see cref="ScriptDispatcher"/> 置位）。
        /// </summary>
        /// <remarks>
        /// 禁用后引擎仍持有组件（不销毁，场景数据不丢），但不再派发任何钩子——
        /// 与 C++ 侧 <c>GameObject::setActive(false)</c> 的效果不同：那边连渲染一起关，
        /// 这边只停脚本，画面状态保持最后一次成功的值。
        /// </remarks>
        public bool IsDisabledByHost { get; internal set; }

        /// <summary>连续失败次数（成功执行一次钩子即清零）。</summary>
        /// <remarks>
        /// 由 <see cref="ScriptDispatcher"/> 维护，脚本只读。用于熔断：
        /// 连续失败达 <see cref="ScriptDispatcher.MaxConsecutiveFailures"/> 次即禁用。
        /// </remarks>
        public int ConsecutiveFailures { get; internal set; }

        /// <summary>
        /// 组件创建时（有 owner，可能尚未挂到场景）。
        /// </summary>
        /// <remarks>
        /// 对应 C++ <c>Component::onCreate()</c>。此时<b>不要</b>访问场景里其它对象
        /// （它们可能还没实例化），也不要调需要物理系统的 API。
        /// </remarks>
        public virtual void OnCreate()
        {
        }

        /// <summary>
        /// 组件挂载到活动场景时。
        /// </summary>
        /// <remarks>对应 C++ <c>Component::onAttach()</c>。</remarks>
        public virtual void OnAttach()
        {
        }

        /// <summary>
        /// 首次 <see cref="OnUpdate"/> 之前执行一次 —— 缓存指针、初始化状态。
        /// </summary>
        /// <remarks>
        /// <para>对应 C++ <c>Behavior::onStart()</c>。</para>
        /// <para>
        /// <b>补跑语义</b>：对象失活期间不驱动脚本，重新激活后 <see cref="OnStart"/>
        /// 仍会执行（如果从未执行过）。这与 C++ <c>BehaviorSystem</c> 的行为一致。
        /// </para>
        /// <para>
        /// <b>在这里做的初始化可能被重复执行</b>：编辑器「进入运行态」会调用
        /// <c>resetAllBehaviors()</c> 把全部脚本置回未启动，于是每次点播放
        /// <see cref="OnStart"/> 都重新跑一遍（Unity 式「每次运行从头开始」）。
        /// 需要跨运行保留的状态请放到 <see cref="OnCreate"/> 或 <see cref="ExportAttribute"/> 字段。
        /// </para>
        /// </remarks>
        public virtual void OnStart()
        {
        }

        /// <summary>
        /// 固定步长执行（默认 60Hz，与物理模拟同拍，且先于本步物理模拟）。
        /// </summary>
        /// <param name="fixedDeltaTime">固定步长（秒）。<b>恒为常量</b>，不要用 <see cref="Time.DeltaTime"/>。</param>
        /// <remarks>
        /// <para>对应 C++ <c>Behavior::onFixedUpdate(float fixedDt)</c>。</para>
        /// <para>
        /// <b>施力 / 设速 / 任何物理操作都应该放这里</b>：固定步保证帧率无关，
        /// 放 <see cref="OnUpdate"/> 会让同样的力在高帧率下施加更多次。
        /// 这是 Unity 教程里最常见的错误之一（在 <c>Update</c> 里用
        /// <c>AddForce(ForceMode.Force)</c>）。
        /// </para>
        /// <para>
        /// <b>单帧最多执行 3 步</b>（防死亡螺旋）。低帧率时超出部分被丢弃，
        /// 表现为慢动作而不是穿透——与 C++ <c>FixedStepAccumulator</c> 的语义一致。
        /// </para>
        /// </remarks>
        public virtual void OnFixedUpdate(float fixedDeltaTime)
        {
        }

        /// <summary>
        /// 每渲染帧执行一次 —— 输入、移动、碰撞检测等。
        /// </summary>
        /// <remarks>
        /// <para>对应 C++ <c>Behavior::onUpdate()</c>。</para>
        /// <para>
        /// 本方法内可用 <see cref="Time.DeltaTime"/>。全局暂停（<c>Game::SetPaused</c>）时
        /// 本方法冻结，但 <see cref="OnStart"/> 仍会执行——与 C++ 侧一致。
        /// </para>
        /// </remarks>
        public virtual void OnUpdate()
        {
        }

        /// <summary>
        /// 与另一个对象开始接触（每个对象对一次）。
        /// </summary>
        /// <param name="other">碰撞对方。</param>
        /// <remarks>
        /// <para>对应 C++ <c>Behavior::onCollisionEnter(GameObject*)</c>。</para>
        /// <para>
        /// 由 <c>PhysicsSystem2D</c> 在物理步进后派发，<b>每固定步一次</b>，
        /// 且仅派发给已执行 <see cref="OnStart"/> 的脚本。回调内可以安全销毁对象 /
        /// 移除组件（播放态走延时删除通道）。
        /// </para>
        /// </remarks>
        public virtual void OnCollisionEnter(GameObject other)
        {
        }

        /// <summary>
        /// 与另一个对象持续接触（每固定步一次）。
        /// </summary>
        /// <param name="other">碰撞对方。</param>
        /// <remarks>对应 C++ <c>Behavior::onCollisionStay(GameObject*)</c>。</remarks>
        public virtual void OnCollisionStay(GameObject other)
        {
        }

        /// <summary>
        /// 与另一个对象结束接触。
        /// </summary>
        /// <param name="other">碰撞对方。</param>
        /// <remarks>对应 C++ <c>Behavior::onCollisionExit(GameObject*)</c>。</remarks>
        public virtual void OnCollisionExit(GameObject other)
        {
        }

        /// <summary>
        /// 组件从场景卸下时。
        /// </summary>
        /// <remarks>对应 C++ <c>Component::onDetach()</c>。在 <see cref="OnDestroy"/> 之前调用。</remarks>
        public virtual void OnDetach()
        {
        }

        /// <summary>
        /// 组件销毁时 —— 释放资源、退订事件。
        /// </summary>
        /// <remarks>
        /// <para>对应 C++ <c>Component::onDestroy()</c>。</para>
        /// <para>
        /// <b>不要在这里访问场景里的其它对象</b>：销毁顺序不保证，其它脚本可能已经没了。
        /// 需要做跨对象清理请用 <c>EventBus</c> 之类的间接通道。
        /// </para>
        /// </remarks>
        public virtual void OnDestroy()
        {
        }

        /// <summary>
        /// 反序列化完成后回调（字段已写入）。
        /// </summary>
        /// <remarks>
        /// <para>对应 C++ <c>Component::onAfterDeserialize()</c>。</para>
        /// <para>
        /// 用途与 C++ 侧相同：重建设置了字段但<b>无法自动触发</b>的引擎状态。
        /// 例：<c>[Export] public string TexturePath</c> 被反序列化直写后，
        /// 需要在这里重新加载纹理——绕过 setter 的直写不会跑任何逻辑。
        /// </para>
        /// </remarks>
        public virtual void OnAfterDeserialize()
        {
        }

        /// <summary>
        /// 检查器直写某个 <c>[Export]</c> 成员之后回调。
        /// </summary>
        /// <param name="memberName">被改写的成员名（C# 里声明时的名字）。</param>
        /// <remarks>
        /// 对应 C++ <c>Component::onFieldChanged(const std::string&amp;)</c>。
        /// 编辑器直接写反射字段绕过了属性 setter，需要在这里同步引擎状态
        /// （如 Box2D 刚体参数）。
        /// </remarks>
        public virtual void OnFieldChanged(string memberName)
        {
        }

        /// <summary>调试输出。</summary>
        public override string ToString()
        {
            string name = IsValid ? Owner.Name : "<invalid>";
            return $"{GetType().FullName}({name})";
        }
    }
}
