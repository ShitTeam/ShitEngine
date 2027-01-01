using System;
using System.Collections.Generic;

using ShitEngine.Runtime;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// <see cref="IWorldBackend"/> 的引擎实现 —— 全部经 C ABI。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 这个类与 <see cref="ScriptHost"/> 的关系：托管侧三个门面
    /// （<c>GameObject</c> / <c>Component</c> / <c>Transform</c>）只认
    /// <see cref="IWorldBackend"/>，而这个类把每个方法映射到 C ABI 的
    /// <c>Scene_*</c> / <c>GameObject_*</c> / <c>Component_*</c> / <c>Transform_*</c>。
    /// 于是"跨语言"这件事只发生在这一个文件里，上层脚本代码一行都不知道。
    /// </para>
    /// <para>
    /// <b>每个方法都做空委托检查</b>（<c>?.</c> + 默认值）：旧引擎可能没有
    /// 某个新函数（表只追加、旧引擎的表更短）。缺失时返回中性值而不是抛异常 ——
    /// 与 C ABI 自己的错误约定一致（失效/不支持一律静默给中性值）。
    /// </para>
    /// </remarks>
    internal sealed class NativeWorldBackend : IWorldBackend
    {
        private readonly EngineApi _api;

        internal NativeWorldBackend(EngineApi api)
        {
            _api = api;
        }

        // ── GameObject ──────────────────────────────

        public string GetName(ulong gameObject)
        {
            var fn = _api.GameObject_GetName;
            if (fn is null) return "";
            return Utf8.Read((buffer, cap) => fn(gameObject, buffer, cap));
        }

        public void SetName(ulong gameObject, string name)
        {
            var fn = _api.GameObject_SetName;
            if (fn is null) return;
            using var utf8 = new Utf8.Utf8Scope(name);
            fn(gameObject, utf8.Pointer);
        }

        public string GetTag(ulong gameObject)
        {
            var fn = _api.GameObject_GetTag;
            if (fn is null) return "";
            return Utf8.Read((buffer, cap) => fn(gameObject, buffer, cap));
        }

        public void SetTag(ulong gameObject, string tag)
        {
            var fn = _api.GameObject_SetTag;
            if (fn is null) return;
            using var utf8 = new Utf8.Utf8Scope(tag);
            fn(gameObject, utf8.Pointer);
        }

        public bool IsActive(ulong gameObject) => (_api.GameObject_IsActive?.Invoke(gameObject) ?? 0) != 0;

        public void SetActive(ulong gameObject, bool active)
        {
            _api.GameObject_SetActive?.Invoke(gameObject, active ? 1 : 0);
        }

        public bool IsActiveInHierarchy(ulong gameObject) =>
            (_api.GameObject_IsActiveInHierarchy?.Invoke(gameObject) ?? 0) != 0;

        public void Destroy(ulong gameObject)
        {
            _api.GameObject_Destroy?.Invoke(gameObject);
        }

        public bool IsAlive(ulong gameObject) => (_api.GameObject_IsAlive?.Invoke(gameObject) ?? 0) != 0;

        // ── Component ───────────────────────────────

        public ulong GetComponent(ulong gameObject, string typeName)
        {
            var fn = _api.GameObject_GetComponent;
            if (fn is null) return 0;
            using var utf8 = new Utf8.Utf8Scope(typeName);
            return fn(gameObject, utf8.Pointer);
        }

        public ulong AddComponent(ulong gameObject, string typeName)
        {
            var fn = _api.GameObject_AddComponent;
            if (fn is null) return 0;
            using var utf8 = new Utf8.Utf8Scope(typeName);
            return fn(gameObject, utf8.Pointer);
        }

        public bool RemoveComponent(ulong gameObject, string typeName)
        {
            var fn = _api.GameObject_RemoveComponent;
            if (fn is null) return false;
            using var utf8 = new Utf8.Utf8Scope(typeName);
            return fn(gameObject, utf8.Pointer) != 0;
        }

        public string GetComponentTypeName(ulong componentUuid)
        {
            var fn = _api.Component_GetTypeName;
            if (fn is null) return "";
            return Utf8.Read((buffer, cap) => fn(componentUuid, buffer, cap));
        }

        public ulong GetComponentOwner(ulong componentUuid) =>
            _api.Component_GetOwner?.Invoke(componentUuid) ?? 0;

        public uint GetComponentTypeId(ulong componentUuid) =>
            _api.Component_GetTypeId?.Invoke(componentUuid) ?? 0u;

        // ── Transform ───────────────────────────────

        public Vector2 GetPosition(ulong gameObject)
        {
            var fn = _api.Transform_GetPosition;
            if (fn is null) return Vector2.Zero;
            var v = fn(gameObject);
            return new Vector2(v.X, v.Y);
        }

        public void SetPosition(ulong gameObject, Vector2 position)
        {
            _api.Transform_SetPosition?.Invoke(gameObject, new NativeVector2 { X = position.X, Y = position.Y });
        }

        public Vector2 GetScale(ulong gameObject)
        {
            var fn = _api.Transform_GetScale;
            if (fn is null) return Vector2.One;
            var v = fn(gameObject);
            return new Vector2(v.X, v.Y);
        }

        public void SetScale(ulong gameObject, Vector2 scale)
        {
            _api.Transform_SetScale?.Invoke(gameObject, new NativeVector2 { X = scale.X, Y = scale.Y });
        }

        public float GetRotation(ulong gameObject) => _api.Transform_GetRotation?.Invoke(gameObject) ?? 0.0f;

        public void SetRotation(ulong gameObject, float degrees)
        {
            _api.Transform_SetRotation?.Invoke(gameObject, degrees);
        }

        // ── Scene ───────────────────────────────────

        public string CurrentSceneName
        {
            get
            {
                var fn = _api.Scene_GetName;
                if (fn is null) return "";
                return Utf8.Read((buffer, cap) => fn(buffer, cap));
            }
        }

        public ulong CurrentSceneGeneration => _api.Scene_GetGeneration?.Invoke() ?? 0UL;

        /// <summary>
        /// 枚举当前场景全部对象 —— **快照**语义。
        /// </summary>
        /// <remarks>
        /// C ABI 的形状是"填调用方缓冲区 + 返回完整总数"，天然给出快照：
        /// 调用方拿到一组句柄之后，即使循环体里销毁了其中某个对象，也只会让
        /// 那个句柄失效（后续调用返回中性值），不会踩到迭代器失效。这正是
        /// 本项目在 C++ 侧崩过多次的写法（<c>AGENTS.md</c>「不要直接删除元素」），
        /// 因此接口从形状上就杜绝了它。
        /// </remarks>
        public IReadOnlyList<GameObject> GetGameObjects()
        {
            var fn = _api.Scene_GetGameObjects;
            if (fn is null) return Array.Empty<GameObject>();

            // 第一趟：总数
            int total = fn(IntPtr.Zero, 0);
            if (total <= 0) return Array.Empty<GameObject>();

            // 第二趟：填缓冲区。用 Marshal.AllocHGlobal 而不是托管数组：
            // 引擎写的是原生 uint64_t*，而托管数组需要 fixed 才稳定。
            int bytes = total * sizeof(ulong);
            IntPtr buffer = System.Runtime.InteropServices.Marshal.AllocHGlobal(bytes);
            try
            {
                int written = fn(buffer, (uint)total);
                if (written <= 0) return Array.Empty<GameObject>();

                var result = new GameObject[written];
                unsafe
                {
                    ulong* handles = (ulong*)buffer;
                    for (int i = 0; i < written; ++i)
                    {
                        result[i] = new GameObject(handles[i]);
                    }
                }

                return result;
            }
            finally
            {
                System.Runtime.InteropServices.Marshal.FreeHGlobal(buffer);
            }
        }

        public ulong FindGameObject(string name)
        {
            var fn = _api.Scene_FindGameObject;
            if (fn is null) return 0;
            using var utf8 = new Utf8.Utf8Scope(name);
            return fn(utf8.Pointer);
        }

        public ulong CreateGameObject(string name)
        {
            var fn = _api.Scene_CreateGameObject;
            if (fn is null) return 0;
            using var utf8 = new Utf8.Utf8Scope(name);
            return fn(utf8.Pointer);
        }

        // ── 层级 ───────────────────────────────────────

        public ulong GetParent(ulong gameObject) => _api.GameObject_GetParent?.Invoke(gameObject) ?? 0;

        public void SetParent(ulong gameObject, ulong parent)
        {
            _api.GameObject_SetParent?.Invoke(gameObject, parent);
        }

        public IReadOnlyList<GameObject> GetChildren(ulong gameObject)
        {
            var fn = _api.GameObject_GetChildren;
            if (fn is null) return Array.Empty<GameObject>();

            int total = fn(gameObject, IntPtr.Zero, 0);
            if (total <= 0) return Array.Empty<GameObject>();

            IntPtr buffer = System.Runtime.InteropServices.Marshal.AllocHGlobal(total * sizeof(ulong));
            try
            {
                int written = fn(gameObject, buffer, (uint)total);
                if (written <= 0) return Array.Empty<GameObject>();
                var result = new GameObject[written];
                unsafe
                {
                    ulong* handles = (ulong*)buffer;
                    for (int i = 0; i < written; ++i)
                    {
                        result[i] = new GameObject(handles[i]);
                    }
                }

                return result;
            }
            finally
            {
                System.Runtime.InteropServices.Marshal.FreeHGlobal(buffer);
            }
        }

        // ── 场景切换 / Prefab ──────────────────────────

        public bool LoadScene(string scenePath)
        {
            var fn = _api.Scene_LoadFromFile;
            if (fn is null) return false;
            using var utf8 = new Utf8.Utf8Scope(scenePath);
            return fn(utf8.Pointer) != 0;
        }

        public ulong InstantiatePrefab(string prefabPath, string name)
        {
            var fn = _api.Scene_InstantiatePrefab;
            if (fn is null) return 0;
            using var pathUtf8 = new Utf8.Utf8Scope(prefabPath);
            using var nameUtf8 = new Utf8.Utf8Scope(name);
            return fn(pathUtf8.Pointer, nameUtf8.Pointer);
        }

        // ── 反射字段 / 属性 ─────────────────────────────

        public string GetFieldJson(ulong componentUuid, string fieldName)
        {
            var fn = _api.Component_GetFieldJson;
            if (fn is null) return "";
            using var nameUtf8 = new Utf8.Utf8Scope(fieldName);
            return Utf8.Read((buffer, cap) => fn(componentUuid, nameUtf8.Pointer, buffer, cap));
        }

        public bool SetFieldJson(ulong componentUuid, string fieldName, string json)
        {
            var fn = _api.Component_SetFieldJson;
            if (fn is null) return false;
            using var nameUtf8 = new Utf8.Utf8Scope(fieldName);
            using var jsonUtf8 = new Utf8.Utf8Scope(json);
            return fn(componentUuid, nameUtf8.Pointer, jsonUtf8.Pointer) != 0;
        }

        public string GetPropertyJson(ulong componentUuid, string propertyName)
        {
            var fn = _api.Component_GetPropertyJson;
            if (fn is null) return "";
            using var nameUtf8 = new Utf8.Utf8Scope(propertyName);
            return Utf8.Read((buffer, cap) => fn(componentUuid, nameUtf8.Pointer, buffer, cap));
        }

        public bool SetPropertyJson(ulong componentUuid, string propertyName, string json)
        {
            var fn = _api.Component_SetPropertyJson;
            if (fn is null) return false;
            using var nameUtf8 = new Utf8.Utf8Scope(propertyName);
            using var jsonUtf8 = new Utf8.Utf8Scope(json);
            return fn(componentUuid, nameUtf8.Pointer, jsonUtf8.Pointer) != 0;
        }

        // ── 内建组件专用操作 ────────────────────────────

        public Vector2 CameraWorldToScreen(ulong componentUuid, Vector2 worldPosition)
        {
            var fn = _api.Camera_WorldToScreen;
            if (fn is null) return Vector2.Zero;
            var v = fn(componentUuid, new NativeVector2 { X = worldPosition.X, Y = worldPosition.Y });
            return new Vector2(v.X, v.Y);
        }

        public Vector2 CameraScreenToWorld(ulong componentUuid, Vector2 screenPosition)
        {
            var fn = _api.Camera_ScreenToWorld;
            if (fn is null) return Vector2.Zero;
            var v = fn(componentUuid, new NativeVector2 { X = screenPosition.X, Y = screenPosition.Y });
            return new Vector2(v.X, v.Y);
        }

        public void AnimatorSetFloat(ulong componentUuid, string name, float value)
        {
            var fn = _api.Animator_SetFloat;
            if (fn is null) return;
            using var nameUtf8 = new Utf8.Utf8Scope(name);
            fn(componentUuid, nameUtf8.Pointer, value);
        }

        public void AnimatorSetBool(ulong componentUuid, string name, bool value)
        {
            var fn = _api.Animator_SetBool;
            if (fn is null) return;
            using var nameUtf8 = new Utf8.Utf8Scope(name);
            fn(componentUuid, nameUtf8.Pointer, value ? 1 : 0);
        }

        public void AnimatorSetTrigger(ulong componentUuid, string name)
        {
            var fn = _api.Animator_SetTrigger;
            if (fn is null) return;
            using var nameUtf8 = new Utf8.Utf8Scope(name);
            fn(componentUuid, nameUtf8.Pointer);
        }

        public int AnimatorGetStateCount(ulong componentUuid) =>
            _api.Animator_GetStateCount?.Invoke(componentUuid) ?? 0;

        public int AnimatorGetCurrentStateIndex(ulong componentUuid) =>
            _api.Animator_GetCurrentStateIndex?.Invoke(componentUuid) ?? -1;

        public string AnimatorGetCurrentStateName(ulong componentUuid)
        {
            var fn = _api.Animator_GetCurrentStateName;
            if (fn is null) return "";
            return Utf8.Read((buffer, cap) => fn(componentUuid, buffer, cap));
        }

        public void AnimatorSetCurrentState(ulong componentUuid, int index)
        {
            _api.Animator_SetCurrentState?.Invoke(componentUuid, index);
        }

        public bool AnimationPlay(ulong componentUuid, string clipName)
        {
            var fn = _api.Animation_Play;
            if (fn is null) return false;
            using var nameUtf8 = new Utf8.Utf8Scope(clipName);
            return fn(componentUuid, nameUtf8.Pointer) != 0;
        }

        public void AnimationStop(ulong componentUuid) => _api.Animation_Stop?.Invoke(componentUuid);

        public void AnimationPause(ulong componentUuid) => _api.Animation_Pause?.Invoke(componentUuid);

        public void AnimationResume(ulong componentUuid) => _api.Animation_Resume?.Invoke(componentUuid);

        public bool AnimationIsPlaying(ulong componentUuid) =>
            (_api.Animation_IsPlaying?.Invoke(componentUuid) ?? 0) != 0;

        public string AnimationGetCurrentName(ulong componentUuid)
        {
            var fn = _api.Animation_GetCurrentName;
            if (fn is null) return "";
            return Utf8.Read((buffer, cap) => fn(componentUuid, buffer, cap));
        }

        public void AudioPlay(ulong componentUuid) => _api.AudioSource_Play?.Invoke(componentUuid);
        public void AudioStop(ulong componentUuid) => _api.AudioSource_Stop?.Invoke(componentUuid);
        public void AudioPause(ulong componentUuid) => _api.AudioSource_Pause?.Invoke(componentUuid);

        public bool RigidBodyHasValidBody(ulong componentUuid) =>
            (_api.RigidBody_HasValidBody?.Invoke(componentUuid) ?? 0) != 0;

        public Vector2 RigidBodyGetLinearVelocity(ulong componentUuid)
        {
            var fn = _api.RigidBody_GetLinearVelocity;
            if (fn is null) return Vector2.Zero;
            var v = fn(componentUuid);
            return new Vector2(v.X, v.Y);
        }

        public void RigidBodySetLinearVelocity(ulong componentUuid, Vector2 velocity)
        {
            _api.RigidBody_SetLinearVelocity?.Invoke(componentUuid,
                new NativeVector2 { X = velocity.X, Y = velocity.Y });
        }

        public void RigidBodyApplyForce(ulong componentUuid, Vector2 force, bool wake)
        {
            _api.RigidBody_ApplyForce?.Invoke(componentUuid,
                new NativeVector2 { X = force.X, Y = force.Y }, wake ? 1 : 0);
        }

        public void RigidBodyApplyForceToCenter(ulong componentUuid, Vector2 force, bool wake)
        {
            _api.RigidBody_ApplyForceToCenter?.Invoke(componentUuid,
                new NativeVector2 { X = force.X, Y = force.Y }, wake ? 1 : 0);
        }

        public void RigidBodyApplyImpulse(ulong componentUuid, Vector2 impulse, bool wake)
        {
            _api.RigidBody_ApplyImpulse?.Invoke(componentUuid,
                new NativeVector2 { X = impulse.X, Y = impulse.Y }, wake ? 1 : 0);
        }

        public void RigidBodySetTransform(ulong componentUuid, Vector2 position, float rotationDegrees)
        {
            _api.RigidBody_SetTransform?.Invoke(componentUuid,
                new NativeVector2 { X = position.X, Y = position.Y }, rotationDegrees);
        }
    }

    /// <summary>
    /// <see cref="ITimeSource"/> 的引擎实现。
    /// </summary>
    /// <remarks>
    /// 数值语义必须与 C++ <c>Shit::Time</c> 一致，否则脚本算出的速度与引擎内建
    /// 组件（<c>AnimationComponent</c> / <c>AudioSource</c>）对不上 —— 表现为
    /// "动画播完了但脚本以为还没完"这类难以归因的偏差。
    /// </remarks>
    internal sealed class NativeTimeSource : ITimeSource
    {
        private readonly EngineApi _api;

        internal NativeTimeSource(EngineApi api)
        {
            _api = api;
        }

        public float DeltaTime => _api.Time_GetDeltaTime?.Invoke() ?? 0.0f;

        public double TotalTime => _api.Time_GetTotalTime?.Invoke() ?? 0.0;

        public int TargetFps => _api.Time_GetTargetFps?.Invoke() ?? 0;

        public void SetTargetFps(int fps)
        {
            _api.Time_SetTargetFps?.Invoke(fps);
        }
    }

    /// <summary>
    /// <see cref="IInputSource"/> 的引擎实现。
    /// </summary>
    /// <remarks>
    /// 三态语义（<c>Down</c> = 刚按下 / <c>Pressed</c> = 按住 / <c>Released</c> = 刚松开）
    /// 与 C++ <c>Shit::Input</c> 完全一致，**刻意与 Unity 相反**——
    /// 理由见 <c>Backends.cs</c> 的说明：脚本作者从 C++ 切到 C# 时不该重新记一套语义。
    /// </remarks>
    internal sealed class NativeInputSource : IInputSource
    {
        private readonly EngineApi _api;

        internal NativeInputSource(EngineApi api)
        {
            _api = api;
        }

        public bool IsKeyDown(KeyCode key) => (_api.Input_IsKeyDown?.Invoke((int)key) ?? 0) != 0;

        public bool IsKeyPressed(KeyCode key) => (_api.Input_IsKeyPressed?.Invoke((int)key) ?? 0) != 0;

        public bool IsKeyReleased(KeyCode key) => (_api.Input_IsKeyReleased?.Invoke((int)key) ?? 0) != 0;

        public bool IsMouseButtonDown(MouseButton button) =>
            (_api.Input_IsMouseButtonDown?.Invoke((int)button) ?? 0) != 0;

        public bool IsMouseButtonPressed(MouseButton button) =>
            (_api.Input_IsMouseButtonPressed?.Invoke((int)button) ?? 0) != 0;

        public bool IsMouseButtonReleased(MouseButton button) =>
            (_api.Input_IsMouseButtonReleased?.Invoke((int)button) ?? 0) != 0;

        public Vector2 MousePosition
        {
            get
            {
                var fn = _api.Input_GetMousePosition;
                if (fn is null) return Vector2.Zero;
                var v = fn();
                return new Vector2(v.X, v.Y);
            }
        }

        public Vector2 MouseScroll
        {
            get
            {
                var fn = _api.Input_GetMouseScroll;
                if (fn is null) return Vector2.Zero;
                var v = fn();
                return new Vector2(v.X, v.Y);
            }
        }

        public bool IsActionDown(string action)
        {
            var fn = _api.Input_IsActionDown;
            if (fn is null) return false;
            using var utf8 = new Utf8.Utf8Scope(action);
            return fn(utf8.Pointer) != 0;
        }

        public bool IsActionPressed(string action)
        {
            var fn = _api.Input_IsActionPressed;
            if (fn is null) return false;
            using var utf8 = new Utf8.Utf8Scope(action);
            return fn(utf8.Pointer) != 0;
        }

        public bool IsActionReleased(string action)
        {
            var fn = _api.Input_IsActionReleased;
            if (fn is null) return false;
            using var utf8 = new Utf8.Utf8Scope(action);
            return fn(utf8.Pointer) != 0;
        }

        public float GetAxis(string axis)
        {
            var fn = _api.Input_GetAxis;
            if (fn is null) return 0.0f;
            using var utf8 = new Utf8.Utf8Scope(axis);
            return fn(utf8.Pointer);
        }
    }

    /// <summary>
    /// <see cref="ILogSink"/> 的引擎实现 —— 脚本日志进引擎同一个 sink。
    /// </summary>
    /// <remarks>
    /// <b>为什么必须走引擎而不是 <c>Console.WriteLine</c>。</b> 脚本日志若只进
    /// 标准输出，编辑器的日志面板看不到它 —— 那是 Unity 用户最常抱怨的一类
    /// 体验问题（"我的 Debug.Log 去哪了"）。因此这里走 <c>Log_Write</c>，
    /// 与引擎内部日志落进同一个 spdlog logger、同一份日志文件、同一个面板。
    /// </remarks>
    internal sealed class NativeLogSink : ILogSink
    {
        private readonly EngineApi _api;

        internal NativeLogSink(EngineApi api)
        {
            _api = api;
        }

        public void Log(ScriptLogLevel level, string message)
        {
            var fn = _api.Log_Write;
            if (fn is null) return;

            // 等级数值是跨语言契约：Trace=0 … Critical=5，与 C++ ShitLogLevel
            // 及 spdlog 完全一致。越界值 C 侧按 INFO 处理（它自己兜底）。
            using var utf8 = new Utf8.Utf8Scope(message);
            fn((int)level, utf8.Pointer);
        }
    }
}
