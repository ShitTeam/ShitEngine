using System;
using System.Collections.Generic;

namespace ShitEngine.Runtime
{
    /// <summary>
    /// 世界访问后端 —— <see cref="GameObject"/> / <see cref="Component"/> / <see cref="Transform"/>
    /// 三个门面的唯一出口。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么要这一层接口而不是直接 P/Invoke。</b>历史教训写满了 <c>AGENTS.md</c>：
    /// 跨 DLL 传 STL 容器崩过一次，<c>type_index</c> 跨编译器不稳定又崩过一次。
    /// 托管/原生边界的正确形状是「窄接口 + 纯值类型」，而把 P/Invoke 直接铺在
    /// 上层三个门面里，会让「换 ABI 版本」「加一层缓存」「在单元测试里跑」全部变成
    /// 改三个文件的重构。这一层把不确定性关在一个文件里。
    /// </para>
    /// <para>
    /// <b>实现者约定（宿主侧）</b>：
    /// <list type="bullet">
    /// <item>全部成员<b>只在主线程调用</b>。引擎是同步单线程模型（<c>AUDIT.md</c> §2.10），
    /// 托管 <c>async</c>/<c>Task</c> 会破这个假设，所以 <c>ScriptBehaviour</c> 刻意
    /// 不暴露任何异步 API，宿主入口也必须做线程断言。</item>
    /// <item><b>不抛异常</b>：失败返回 <see langword="false"/> / <see langword="null"/> / <c>0</c>。
    /// 异常穿越 P/Invoke 边界等于进程崩溃。</item>
    /// <item>句柄是**不透明整数**，<b>不是指针</b>。目标销毁后句柄失效，调用返回假值即可，
    /// 不能让托管侧拿着能解引用的东西。</item>
    /// </list>
    /// </para>
    /// </remarks>
    public interface IWorldBackend
    {
        // ── GameObject ──────────────────────────────────

        /// <summary>取对象名。句柄无效时返回空串。</summary>
        string GetName(ulong gameObject);

        /// <summary>改对象名。句柄无效时无操作。</summary>
        void SetName(ulong gameObject, string name);

        /// <summary>取标签。</summary>
        string GetTag(ulong gameObject);

        /// <summary>改标签。</summary>
        void SetTag(ulong gameObject, string tag);

        /// <summary>自身启用标志（不含父链）。</summary>
        bool IsActive(ulong gameObject);

        /// <summary>设置自身启用标志（Unity 语义：父失活子随失活）。</summary>
        void SetActive(ulong gameObject, bool active);

        /// <summary>层级生效状态（自身与所有祖先都启用）。</summary>
        bool IsActiveInHierarchy(ulong gameObject);

        /// <summary>标记销毁（帧末由引擎统一清理）。</summary>
        void Destroy(ulong gameObject);

        /// <summary>对象是否仍然存活（已标记销毁但尚未清理时返回 <see langword="true"/>）。</summary>
        bool IsAlive(ulong gameObject);

        // ── Component ───────────────────────────────────

        /// <summary>
        /// 取对象上指定类型组件的句柄；不存在返回 <c>0</c>。
        /// </summary>
        /// <param name="gameObject">目标对象句柄。</param>
        /// <param name="typeName">
        /// 组件类型名（裸名，无命名空间；与 C++ <c>TypeInfo::name</c> 同形）。
        /// </param>
        ulong GetComponent(ulong gameObject, string typeName);

        /// <summary>添加组件并返回句柄；已存在同类型时返回已有的；失败返回 <c>0</c>。</summary>
        ulong AddComponent(ulong gameObject, string typeName);

        /// <summary>移除组件；成功返回 <see langword="true"/>。</summary>
        bool RemoveComponent(ulong gameObject, string typeName);

        /// <summary>
        /// 按组件 UUID 解析并返回其**类型名**（<c>ComponentRef&lt;T&gt;::Get()</c> 的类型校验通道）。
        /// </summary>
        /// <param name="componentUuid">组件持久 ID。</param>
        /// <returns>组件类型名（裸名或 C# 全名，与注册时一致）；不存在返回空串。</returns>
        /// <remarks>
        /// <para>
        /// <b>为什么返回类型名而不是返回一个现成的包装对象。</b> 后端在 C++ 侧，
        /// 它不知道托管包装类的存在，更没法 <c>new</c> 一个 <see cref="Component"/> 派生类。
        /// 让后端返回「这是 UIText」而由托管侧自己构造对应包装类，
        /// 责任划分才干净：类型身份在引擎，对象构造在托管。
        /// </para>
        /// <para>
        /// 这与 C++ <c>ComponentRef&lt;T&gt;::get()</c> 的 <c>dynamic_cast&lt;T*&gt;</c>
        /// 是同一语义：先问身份，再按身份构造，身份不符即 null。
        /// </para>
        /// </remarks>
        string GetComponentTypeName(ulong componentUuid);

        /// <summary>取组件所属对象的句柄；无效返回 <c>0</c>。</summary>
        ulong GetComponentOwner(ulong componentUuid);

        /// <summary>取组件的稳定类型 ID（跨语言身份；<c>0</c> = 未挂载）。</summary>
        /// <remarks>对应 C++ <c>Component::getTypeId()</c>。</remarks>
        uint GetComponentTypeId(ulong componentUuid);

        // ── Transform ───────────────────────────────────

        /// <summary>取对象位置（无 Transform 时返回零向量）。</summary>
        Vector2 GetPosition(ulong gameObject);

        /// <summary>设对象位置。</summary>
        void SetPosition(ulong gameObject, Vector2 position);

        /// <summary>取缩放。</summary>
        Vector2 GetScale(ulong gameObject);

        /// <summary>设缩放。</summary>
        void SetScale(ulong gameObject, Vector2 scale);

        /// <summary>取旋转（角度制）。</summary>
        float GetRotation(ulong gameObject);

        /// <summary>设旋转（角度制）。</summary>
        void SetRotation(ulong gameObject, float degrees);

        // ── Scene ───────────────────────────────────────

        /// <summary>当前场景名（无场景时返回空串）。</summary>
        string CurrentSceneName { get; }

        /// <summary>场景结构代数（任何对象/组件增删、改名、改父都会递增）。</summary>
        ulong CurrentSceneGeneration { get; }

        /// <summary>遍历当前场景的全部对象（<b>必须返回快照</b>——调用方可能在遍历中增删对象）。</summary>
        /// <remarks>
        /// 返回 <see cref="System.Collections.Generic.IReadOnlyList{T}"/> 而不是迭代器：
        /// 迭代器会鼓励「边遍历边删」，而那种写法在本项目里崩过多次（见 <c>AGENTS.md</c>）。
        /// </remarks>
        System.Collections.Generic.IReadOnlyList<GameObject> GetGameObjects();

        /// <summary>按名查找对象；找不到返回 <c>0</c>。</summary>
        ulong FindGameObject(string name);

        /// <summary>创建对象（创建即属于场景）；失败返回 <c>0</c>。</summary>
        ulong CreateGameObject(string name);

        // ── 层级 ────────────────────────────────────────
        ulong GetParent(ulong gameObject);
        void SetParent(ulong gameObject, ulong parent);
        IReadOnlyList<GameObject> GetChildren(ulong gameObject);

        // ── 场景切换 / Prefab ────────────────────────────
        bool LoadScene(string scenePath);
        ulong InstantiatePrefab(string prefabPath, string name);

        // ── 组件反射字段 / 属性（JSON 文本，形状同 FieldCodec）──
        string GetFieldJson(ulong componentUuid, string fieldName);
        bool SetFieldJson(ulong componentUuid, string fieldName, string json);
        string GetPropertyJson(ulong componentUuid, string propertyName);
        bool SetPropertyJson(ulong componentUuid, string propertyName, string json);

        // ── 内建组件专用操作 ─────────────────────────────
        Vector2 CameraWorldToScreen(ulong componentUuid, Vector2 worldPosition);
        Vector2 CameraScreenToWorld(ulong componentUuid, Vector2 screenPosition);

        void AnimatorSetFloat(ulong componentUuid, string name, float value);
        void AnimatorSetBool(ulong componentUuid, string name, bool value);
        void AnimatorSetTrigger(ulong componentUuid, string name);
        int AnimatorGetStateCount(ulong componentUuid);
        int AnimatorGetCurrentStateIndex(ulong componentUuid);
        string AnimatorGetCurrentStateName(ulong componentUuid);
        void AnimatorSetCurrentState(ulong componentUuid, int index);

        bool AnimationPlay(ulong componentUuid, string clipName);
        void AnimationStop(ulong componentUuid);
        void AnimationPause(ulong componentUuid);
        void AnimationResume(ulong componentUuid);
        bool AnimationIsPlaying(ulong componentUuid);
        string AnimationGetCurrentName(ulong componentUuid);

        void AudioPlay(ulong componentUuid);
        void AudioStop(ulong componentUuid);
        void AudioPause(ulong componentUuid);

        bool RigidBodyHasValidBody(ulong componentUuid);
        Vector2 RigidBodyGetLinearVelocity(ulong componentUuid);
        void RigidBodySetLinearVelocity(ulong componentUuid, Vector2 velocity);
        void RigidBodyApplyForce(ulong componentUuid, Vector2 force, bool wake);
        void RigidBodyApplyForceToCenter(ulong componentUuid, Vector2 force, bool wake);
        void RigidBodyApplyImpulse(ulong componentUuid, Vector2 impulse, bool wake);
        void RigidBodySetTransform(ulong componentUuid, Vector2 position, float rotationDegrees);
    }

    /// <summary>
    /// 时间源 —— <see cref="ShitEngine.Time"/> 的出口。
    /// </summary>
    /// <remarks>
    /// 对应 C++ <c>Shit::Time</c>。数值语义必须一致，否则脚本里算出来的速度
    /// 和引擎内建组件（<c>AnimationComponent</c> / <c>AudioSource</c>）对不上。
    /// </remarks>
    public interface ITimeSource
    {
        /// <summary>上一帧耗时（秒）。</summary>
        float DeltaTime { get; }

        /// <summary>引擎启动至今的总时长（秒）。</summary>
        double TotalTime { get; }

        /// <summary>目标帧率上限（0 = 不限）。</summary>
        int TargetFps { get; }

        /// <summary>设帧率上限（0 = 不限）。</summary>
        void SetTargetFps(int fps);
    }

    /// <summary>
    /// 输入源 —— <see cref="ShitEngine.Input"/> 的出口。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 命名与 C++ <c>Shit::Input</c> 完全一致（<c>IsKeyDown</c> 而非 Unity 的
    /// <c>GetKeyDown</c>），因为三态语义在两边是同一套定义：
    /// </para>
    /// <list type="table">
    /// <item><term><c>Down</c></term><description>刚按下（仅一帧）</description></item>
    /// <item><term><c>Pressed</c></term><description>持续按住</description></item>
    /// <item><term><c>Released</c></term><description>刚松开（仅一帧）</description></item>
    /// </list>
    /// <para>
    /// <b>注意这与 Unity 相反</b>（Unity 的 <c>GetKeyDown</c> = 刚按下、<c>GetKey</c> = 按住）。
    /// 两边用词一致比跟 Unity 一致更重要：脚本作者从 C++ 切到 C# 时不该重新记一套语义。
    /// </para>
    /// </remarks>
    public interface IInputSource
    {
        /// <summary>是否刚按下（仅一帧）。</summary>
        bool IsKeyDown(KeyCode key);

        /// <summary>是否持续按住。</summary>
        bool IsKeyPressed(KeyCode key);

        /// <summary>是否刚松开（仅一帧）。</summary>
        bool IsKeyReleased(KeyCode key);

        /// <summary>鼠标键是否刚按下。</summary>
        bool IsMouseButtonDown(MouseButton button);

        /// <summary>鼠标键是否持续按住。</summary>
        bool IsMouseButtonPressed(MouseButton button);

        /// <summary>鼠标键是否刚松开。</summary>
        bool IsMouseButtonReleased(MouseButton button);

        /// <summary>鼠标位置（逻辑坐标）。</summary>
        Vector2 MousePosition { get; }

        /// <summary>本帧滚轮增量。</summary>
        Vector2 MouseScroll { get; }

        /// <summary>动作是否刚触发（配置在项目的输入映射里）。</summary>
        bool IsActionDown(string action);

        /// <summary>动作是否持续触发。</summary>
        bool IsActionPressed(string action);

        /// <summary>动作是否刚结束。</summary>
        bool IsActionReleased(string action);

        /// <summary>轴值（-1 / 0 / 1）。</summary>
        float GetAxis(string axis);
    }

    /// <summary>
    /// 日志出口 —— <see cref="ShitEngine.Debug"/> 的出口。
    /// </summary>
    /// <remarks>
    /// 对应 C++ 的四套宏（<c>ST_TRACE</c> … <c>ST_CRITICAL</c>）。托管侧不直接
    /// 调 <c>Console.WriteLine</c>：脚本日志必须和引擎日志进同一个 sink，
    /// 否则编辑器的日志面板看不到脚本输出——那是 Unity 用户最常抱怨的一类体验问题。
    /// </remarks>
    public interface ILogSink
    {
        /// <summary>写一条日志。</summary>
        void Log(ScriptLogLevel level, string message);
    }
}
