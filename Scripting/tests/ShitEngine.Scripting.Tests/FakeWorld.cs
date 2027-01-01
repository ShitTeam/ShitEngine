using System;
using System.Collections.Generic;
using ShitEngine.Runtime;

namespace ShitEngine.Tests
{
    /// <summary>
    /// 测试用的内存世界 —— 一个极小的假引擎，只实现托管包装层用到的那部分语义。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>它不是 mock 框架的产物，是手写的小实现。</b> 理由与 C++ 侧
    /// <c>Tests/</c> 的取舍一致：这些用例要校验的是「包装层的语义是否与引擎一致」，
    /// 用 mock 只会把断言变成「我调了哪个方法」，而真正该校验的是
    /// 「对象销毁后 <c>IsValid</c> 是否为假」「组件移除后引用是否失效」这类行为。
    /// </para>
    /// <para>
    /// 刻意实现的语义（每一条都对应引擎里的一处真实约束）：
    /// <list type="bullet">
    /// <item>对象销毁是<b>标记式</b>的，<see cref="IsAlive"/> 立即变假（引擎是帧末清理，
    /// 但托管侧能观察到的边界就是 IsAlive）。</item>
    /// <item>每种组件只有一个实例（<c>AddComponent</c> 返回已有的）。</item>
    /// <item>组件有 64 位 UUID，<c>ResolveComponent</c> 按 UUID 解析。</item>
    /// <item>对象必有 Transform（引擎不变量）。</item>
    /// </list>
    /// </para>
    /// </remarks>
    public sealed class FakeWorld : IWorldBackend, ITimeSource, IInputSource, ILogSink
    {
        private readonly Dictionary<ulong, FakeObject> _objects = new Dictionary<ulong, FakeObject>();
        private readonly Dictionary<ulong, FakeComponent> _componentsByUuid = new Dictionary<ulong, FakeComponent>();
        private readonly Dictionary<ulong, Dictionary<string, string>> _componentFields = new Dictionary<ulong, Dictionary<string, string>>();
        private readonly Dictionary<ulong, Dictionary<string, string>> _componentProperties = new Dictionary<ulong, Dictionary<string, string>>();
        private readonly Dictionary<ulong, Vector2> _linearVelocities = new Dictionary<ulong, Vector2>();
        private ulong _nextObjectHandle = 1;
        private ulong _nextUuid = 1000;
        private ulong _generation;

        /// <summary>最近一次 LoadScene 的路径（测试断言用）。</summary>
        public string LastLoadedScene { get; private set; } = "";

        /// <summary>最近一次实例化 Prefab 的路径（测试断言用）。</summary>
        public string LastInstantiatedPrefab { get; private set; } = "";

        /// <summary>音频组件是否处于播放状态（测试断言用）。</summary>
        public bool AudioIsPlaying { get; private set; }

        /// <summary>Animator 当前状态索引。</summary>
        public int AnimatorCurrentState { get; set; } = -1;

        /// <summary>Animator 最近设置的参数。</summary>
        public Dictionary<string, float> AnimatorFloats { get; } = new Dictionary<string, float>(StringComparer.Ordinal);

        /// <summary>Animator 最近设置的布尔参数。</summary>
        public HashSet<string> AnimatorBools { get; } = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>Animator 最近触发的触发器。</summary>
        public HashSet<string> AnimatorTriggers { get; } = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>最近调用 Animation.Play 的剪辑名。</summary>
        public string AnimationCurrentClip { get; private set; } = "";

        /// <summary>Animation 是否正在播放。</summary>
        public bool AnimationPlaying { get; private set; }

        /// <summary>写进日志的条目（测试断言用）。</summary>
        public List<(ScriptLogLevel Level, string Message)> Logs { get; } = new List<(ScriptLogLevel, string)>();

        /// <summary>预设的按键状态。</summary>
        public HashSet<KeyCode> DownKeys { get; } = new HashSet<KeyCode>();

        /// <summary>预设的按住状态。</summary>
        public HashSet<KeyCode> PressedKeys { get; } = new HashSet<KeyCode>();

        /// <summary>预设的动作状态。</summary>
        public HashSet<string> DownActions { get; } = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>预设的轴值。</summary>
        public Dictionary<string, float> Axes { get; } = new Dictionary<string, float>(StringComparer.Ordinal);

        /// <summary>创建一个对象（含 Transform）。</summary>
        public GameObject CreateObject(string name)
        {
            ulong handle = _nextObjectHandle++;
            var obj = new FakeObject { Handle = handle, Name = name };
            _objects[handle] = obj;

            // 引擎不变量：对象必有 Transform
            AddComponentInternal(obj, BuiltInComponentNames.Transform);

            _generation++;
            return new GameObject(handle);
        }

        /// <summary>销毁一个对象（级联删除其组件索引）。</summary>
        public void DestroyObject(ulong handle)
        {
            if (!_objects.TryGetValue(handle, out FakeObject? obj)) return;
            obj.Alive = false;

            foreach (FakeComponent component in obj.Components.Values)
            {
                _componentsByUuid.Remove(component.Uuid);
            }

            obj.Components.Clear();
            _generation++;
        }

        /// <summary>把一个对象挪到指定位置（供 Transform 断言）。</summary>
        public void SetRawPosition(ulong handle, Vector2 position)
        {
            if (_objects.TryGetValue(handle, out FakeObject? obj)) obj.Position = position;
        }

        // ── IWorldBackend ───────────────────────────────

        public string GetName(ulong gameObject) => Lookup(gameObject)?.Name ?? "";

        public void SetName(ulong gameObject, string name)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is null) return;
            obj.Name = name ?? "";
            _generation++;
        }

        public string GetTag(ulong gameObject) => Lookup(gameObject)?.Tag ?? "";

        public void SetTag(ulong gameObject, string tag)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is null) return;
            obj.Tag = tag ?? "";
            _generation++;
        }

        public bool IsActive(ulong gameObject) => Lookup(gameObject)?.Active ?? false;

        public void SetActive(ulong gameObject, bool active)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is null) return;
            obj.Active = active;
            _generation++;
        }

        public bool IsActiveInHierarchy(ulong gameObject) => IsActive(gameObject);

        public void Destroy(ulong gameObject) => DestroyObject(gameObject);

        public bool IsAlive(ulong gameObject) => Lookup(gameObject) is not null;

        public ulong GetComponent(ulong gameObject, string typeName)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is null) return 0;
            return obj.Components.TryGetValue(typeName ?? "", out FakeComponent? component) ? component.Uuid : 0;
        }

        public ulong AddComponent(ulong gameObject, string typeName)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is null) return 0;
            return AddComponentInternal(obj, typeName ?? "");
        }

        public bool RemoveComponent(ulong gameObject, string typeName)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is null) return false;
            if (!obj.Components.TryGetValue(typeName ?? "", out FakeComponent? component)) return false;

            obj.Components.Remove(typeName!);
            _componentsByUuid.Remove(component.Uuid);
            _generation++;
            return true;
        }

        public string GetComponentTypeName(ulong componentUuid)
        {
            if (componentUuid == 0) return "";
            return _componentsByUuid.TryGetValue(componentUuid, out FakeComponent? component) ? component.TypeName : "";
        }

        public ulong GetComponentOwner(ulong componentUuid)
        {
            if (componentUuid == 0) return 0;
            return _componentsByUuid.TryGetValue(componentUuid, out FakeComponent? component) ? component.OwnerHandle : 0;
        }

        public uint GetComponentTypeId(ulong componentUuid)
        {
            if (!_componentsByUuid.TryGetValue(componentUuid, out FakeComponent? component)) return 0;
            // 稳定类型 ID：假世界用名字哈希模拟（只要求非 0 且稳定）
            return component.TypeId;
        }

        public Vector2 GetPosition(ulong gameObject) => Lookup(gameObject)?.Position ?? Vector2.Zero;

        public void SetPosition(ulong gameObject, Vector2 position)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is not null) obj.Position = position;
        }

        public Vector2 GetScale(ulong gameObject) => Lookup(gameObject)?.Scale ?? Vector2.One;

        public void SetScale(ulong gameObject, Vector2 scale)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is not null) obj.Scale = scale;
        }

        public float GetRotation(ulong gameObject) => Lookup(gameObject)?.Rotation ?? 0.0f;

        public void SetRotation(ulong gameObject, float degrees)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is not null) obj.Rotation = degrees;
        }

        public string CurrentSceneName { get; set; } = "TestScene";

        public ulong CurrentSceneGeneration => _generation;

        public IReadOnlyList<GameObject> GetGameObjects()
        {
            var result = new List<GameObject>();
            foreach (FakeObject obj in _objects.Values)
            {
                if (obj.Alive) result.Add(new GameObject(obj.Handle));
            }

            return result;
        }

        public ulong FindGameObject(string name)
        {
            foreach (FakeObject obj in _objects.Values)
            {
                if (obj.Alive && string.Equals(obj.Name, name, StringComparison.Ordinal)) return obj.Handle;
            }

            return 0;
        }

        public ulong CreateGameObject(string name) => CreateObject(name ?? "").Handle;

        // ── 层级 ───────────────────────────────────────

        public ulong GetParent(ulong gameObject) => Lookup(gameObject)?.Parent?.Handle ?? 0;

        public void SetParent(ulong gameObject, ulong parent)
        {
            FakeObject? child = Lookup(gameObject);
            if (child is null) return;
            FakeObject? newParent = Lookup(parent);
            if (newParent == child) return;

            // 防环：newParent 不得在 child 的子树中
            for (FakeObject? p = newParent; p is not null; p = p.Parent)
            {
                if (ReferenceEquals(p, child)) return;
            }

            child.Parent?.Children.Remove(child);
            child.Parent = newParent;
            if (newParent is not null && !newParent.Children.Contains(child))
            {
                newParent.Children.Add(child);
            }

            _generation++;
        }

        public IReadOnlyList<GameObject> GetChildren(ulong gameObject)
        {
            FakeObject? obj = Lookup(gameObject);
            if (obj is null) return Array.Empty<GameObject>();
            var result = new GameObject[obj.Children.Count];
            for (int i = 0; i < result.Length; ++i) result[i] = new GameObject(obj.Children[i].Handle);
            return result;
        }

        // ── 场景切换 / Prefab ──────────────────────────

        public bool LoadScene(string scenePath)
        {
            if (string.IsNullOrEmpty(scenePath)) return false;
            LastLoadedScene = scenePath;
            return true;
        }

        public ulong InstantiatePrefab(string prefabPath, string name)
        {
            if (string.IsNullOrEmpty(prefabPath)) return 0;
            LastInstantiatedPrefab = prefabPath;
            string resolved = string.IsNullOrEmpty(name) ? "Prefab" : name;
            return CreateObject(resolved).Handle;
        }

        // ── 反射字段 / 属性 ─────────────────────────────

        public string GetFieldJson(ulong componentUuid, string fieldName)
        {
            if (!_componentsByUuid.ContainsKey(componentUuid)) return "";
            return _componentFields.TryGetValue(componentUuid, out Dictionary<string, string>? fields) &&
                   fields.TryGetValue(fieldName ?? "", out string? value) ? value : "";
        }

        public bool SetFieldJson(ulong componentUuid, string fieldName, string json)
        {
            if (!_componentsByUuid.ContainsKey(componentUuid)) return false;
            if (!_componentFields.TryGetValue(componentUuid, out Dictionary<string, string>? fields))
            {
                fields = new Dictionary<string, string>(StringComparer.Ordinal);
                _componentFields[componentUuid] = fields;
            }

            fields[fieldName ?? ""] = json ?? "";
            return true;
        }

        public string GetPropertyJson(ulong componentUuid, string propertyName)
        {
            if (!_componentsByUuid.ContainsKey(componentUuid)) return "";
            return _componentProperties.TryGetValue(componentUuid, out Dictionary<string, string>? props) &&
                   props.TryGetValue(propertyName ?? "", out string? value) ? value : "";
        }

        public bool SetPropertyJson(ulong componentUuid, string propertyName, string json)
        {
            if (!_componentsByUuid.ContainsKey(componentUuid)) return false;
            if (!_componentProperties.TryGetValue(componentUuid, out Dictionary<string, string>? props))
            {
                props = new Dictionary<string, string>(StringComparer.Ordinal);
                _componentProperties[componentUuid] = props;
            }

            props[propertyName ?? ""] = json ?? "";
            return true;
        }

        // ── 内建组件专用操作 ────────────────────────────

        public Vector2 CameraWorldToScreen(ulong componentUuid, Vector2 worldPosition) => worldPosition;

        public Vector2 CameraScreenToWorld(ulong componentUuid, Vector2 screenPosition) => screenPosition;

        public void AnimatorSetFloat(ulong componentUuid, string name, float value) =>
            AnimatorFloats[name ?? ""] = value;

        public void AnimatorSetBool(ulong componentUuid, string name, bool value)
        {
            if (value) AnimatorBools.Add(name ?? "");
            else AnimatorBools.Remove(name ?? "");
        }

        public void AnimatorSetTrigger(ulong componentUuid, string name) => AnimatorTriggers.Add(name ?? "");

        public int AnimatorGetStateCount(ulong componentUuid) => 3;

        public int AnimatorGetCurrentStateIndex(ulong componentUuid) => AnimatorCurrentState;

        public string AnimatorGetCurrentStateName(ulong componentUuid) =>
            AnimatorCurrentState >= 0 ? $"state{AnimatorCurrentState}" : "";

        public void AnimatorSetCurrentState(ulong componentUuid, int index) => AnimatorCurrentState = index;

        public bool AnimationPlay(ulong componentUuid, string clipName)
        {
            if (string.IsNullOrEmpty(clipName)) return false;
            AnimationCurrentClip = clipName;
            AnimationPlaying = true;
            return true;
        }

        public void AnimationStop(ulong componentUuid) => AnimationPlaying = false;

        public void AnimationPause(ulong componentUuid) => AnimationPlaying = false;

        public void AnimationResume(ulong componentUuid) => AnimationPlaying = true;

        public bool AnimationIsPlaying(ulong componentUuid) => AnimationPlaying;

        public string AnimationGetCurrentName(ulong componentUuid) => AnimationCurrentClip;

        public void AudioPlay(ulong componentUuid) => AudioIsPlaying = true;

        public void AudioStop(ulong componentUuid) => AudioIsPlaying = false;

        public void AudioPause(ulong componentUuid) => AudioIsPlaying = false;

        public bool RigidBodyHasValidBody(ulong componentUuid) => _componentsByUuid.ContainsKey(componentUuid);

        public Vector2 RigidBodyGetLinearVelocity(ulong componentUuid) =>
            _linearVelocities.TryGetValue(componentUuid, out Vector2 v) ? v : Vector2.Zero;

        public void RigidBodySetLinearVelocity(ulong componentUuid, Vector2 velocity) =>
            _linearVelocities[componentUuid] = velocity;

        public void RigidBodyApplyForce(ulong componentUuid, Vector2 force, bool wake)
        {
        }

        public void RigidBodyApplyForceToCenter(ulong componentUuid, Vector2 force, bool wake)
        {
        }

        public void RigidBodyApplyImpulse(ulong componentUuid, Vector2 impulse, bool wake)
        {
        }

        public void RigidBodySetTransform(ulong componentUuid, Vector2 position, float rotationDegrees)
        {
            if (_componentsByUuid.TryGetValue(componentUuid, out FakeComponent? comp) &&
                _objects.TryGetValue(comp.OwnerHandle, out FakeObject? obj))
            {
                obj.Position = position;
                obj.Rotation = rotationDegrees;
            }
        }

        // ── ITimeSource ────────────────────────────────

        public float DeltaTime { get; set; } = 1.0f / 60.0f;

        public double TotalTime { get; set; }

        public int TargetFps { get; set; } = 144;

        public void SetTargetFps(int fps) => TargetFps = fps;

        // ── IInputSource ───────────────────────────────

        public bool IsKeyDown(KeyCode key) => DownKeys.Contains(key);

        public bool IsKeyPressed(KeyCode key) => PressedKeys.Contains(key);

        public bool IsKeyReleased(KeyCode key) => false;

        public bool IsMouseButtonDown(MouseButton button) => false;

        public bool IsMouseButtonPressed(MouseButton button) => false;

        public bool IsMouseButtonReleased(MouseButton button) => false;

        public Vector2 MousePosition { get; set; }

        public Vector2 MouseScroll { get; set; }

        public bool IsActionDown(string action) => DownActions.Contains(action ?? "");

        public bool IsActionPressed(string action) => false;

        public bool IsActionReleased(string action) => false;

        public float GetAxis(string axis) => Axes.TryGetValue(axis ?? "", out float v) ? v : 0.0f;

        // ── ILogSink ───────────────────────────────────

        public void Log(ScriptLogLevel level, string message) => Logs.Add((level, message ?? ""));

        // ── 内部 ───────────────────────────────────────

        private FakeObject? Lookup(ulong handle)
        {
            if (handle == 0) return null;
            return _objects.TryGetValue(handle, out FakeObject? obj) && obj.Alive ? obj : null;
        }

        private ulong AddComponentInternal(FakeObject obj, string typeName)
        {
            // 每种组件只有一个实例：已存在则返回已有的（与 C++ addComponent<T> 一致）
            if (obj.Components.TryGetValue(typeName, out FakeComponent? existing)) return existing.Uuid;

            var component = new FakeComponent
            {
                Uuid = _nextUuid++,
                OwnerHandle = obj.Handle,
                TypeName = typeName,
                TypeId = StableTypeId(typeName),
            };

            obj.Components[typeName] = component;
            _componentsByUuid[component.Uuid] = component;
            _generation++;
            return component.Uuid;
        }

        private static uint StableTypeId(string typeName)
        {
            // 稳定即可（测试只校验非 0），不必与引擎一致
            uint hash = 2166136261;
            foreach (char c in typeName ?? "")
            {
                hash = (hash ^ c) * 16777619;
            }

            return hash == 0 ? 1u : hash;
        }

        private sealed class FakeObject
        {
            public ulong Handle;
            public string Name = "";
            public string Tag = "";
            public bool Active = true;
            public bool Alive = true;
            public Vector2 Position;
            public Vector2 Scale = Vector2.One;
            public float Rotation;
            public FakeObject? Parent;
            public List<FakeObject> Children = new List<FakeObject>();
            public Dictionary<string, FakeComponent> Components = new Dictionary<string, FakeComponent>(StringComparer.Ordinal);
        }

        private sealed class FakeComponent
        {
            public ulong Uuid;
            public ulong OwnerHandle;
            public string TypeName = "";
            public uint TypeId;
        }
    }

    /// <summary>测试夹具：挂载假世界，测试结束后卸载（避免测试之间互相污染）。</summary>
    public sealed class FakeWorldFixture : IDisposable
    {
        /// <summary>假世界实例。</summary>
        public FakeWorld World { get; }

        /// <summary>构造并挂载。</summary>
        public FakeWorldFixture()
        {
            World = new FakeWorld();
            ScriptHost.Attach(new ScriptWorld("TestWorld", World, World, World, World));
        }

        /// <inheritdoc />
        public void Dispose()
        {
            ScriptHost.Detach();
        }
    }

    /// <summary>自定义组件的测试包装（验证 <see cref="NativeComponentAttribute"/> 路径）。</summary>
    [NativeComponent("UIText")]
    public class UiTextWrapper : Component
    {
        public UiTextWrapper()
        {
        }

        public UiTextWrapper(ulong uuid)
            : base(uuid)
        {
        }
    }

    /// <summary>没有 <see cref="NativeComponentAttribute"/> 的包装类（验证全名回退）。</summary>
    public class BareWrapper : Component
    {
        public BareWrapper()
        {
        }
    }
}
