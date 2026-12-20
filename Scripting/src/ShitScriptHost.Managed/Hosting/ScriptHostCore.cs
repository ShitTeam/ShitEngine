using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;

using ShitEngine.Reflection;
using ShitEngine.Runtime;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// 脚本宿主的全部逻辑 —— <c>ShitScriptHostApi</c> 每一个成员的实现。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>这个类被设计成"可以被单元测试直接实例化"的</b>：它不自己 boot CLR，
    /// 不依赖 hostfxr，只接收一个 <see cref="EngineApi"/>（引擎函数表）并
    /// 暴露普通的 C# 方法。<see cref="AbiExports"/> 才是把它接到 C ABI 上的那层。
    /// 这样"宿主逻辑"能被 xunit 直接测（用假的 <see cref="EngineApi"/>），
    /// 而"怎么启动 CLR"只有原生 shim 一个地方需要调对。
    /// </para>
    /// <para>
    /// <b>线程模型</b>：全部成员只在主线程调用（引擎是同步单线程模型）。
    /// 每个入口都做线程断言 —— 引擎侧一旦误从工作线程调进来，这里会立刻
    /// 明确报错，而不是产生偶发的数据竞争（那种 bug 在单线程引擎里几乎无法复现）。
    /// </para>
    /// <para>
    /// <b>异常绝不外泄</b>：每个对外的入口都包在 <see cref="Guard{T}"/> /
    /// <see cref="Guard(Action)"/> 里。跨 P/Invoke 抛托管异常 = 进程崩溃，
    /// 而脚本是最容易抛异常的代码（空引用、越界、第三方库）。
    /// </para>
    /// </remarks>
    internal sealed class ScriptHostCore
    {
        private readonly EngineApi _api;
        private readonly ScriptTypeRegistry _types = new();
        private readonly ScriptInstanceTable _instances = new();
        private readonly int _mainThreadId;
        private string _assemblyPath = "";
        private string _lastError = "";
        private bool _ready;

        internal ScriptHostCore(EngineApi api)
        {
            _api = api;
            _mainThreadId = Environment.CurrentManagedThreadId;
        }

        /// <summary>宿主是否已就绪（世界已挂载、类型表已建）。</summary>
        internal bool IsReady => _ready;

        /// <summary>最近一次失败描述（空串 = 无失败）。</summary>
        internal string LastError => _lastError;

        /// <summary>已注册类型数。</summary>
        internal int TypeCount => _types.Count;

        /// <summary>脚本程序集路径（诊断用）。</summary>
        internal string AssemblyPath => _assemblyPath;

        /// <summary>
        /// 初始化：挂载 <see cref="ScriptWorld"/> 并加载脚本程序集。
        /// </summary>
        /// <param name="assemblyPath">脚本程序集路径；空串 = 只建世界不加载脚本。</param>
        /// <returns>成功返回 <see langword="true"/>。</returns>
        internal bool Initialize(string assemblyPath)
        {
            return Guard(() =>
            {
                // 反射表必须已初始化，否则托管侧按类型名加组件会全部失败。
                // 引擎正常流程里 Game::Init() 已做；这里幂等补一次（纯宿主场景）。
                NativeEngine.InitReflectionTypes();

                var world = new ScriptWorld(
                    _api.Scene_GetName is not null ? ReadSceneName() : "",
                    new NativeWorldBackend(_api),
                    new NativeTimeSource(_api),
                    new NativeInputSource(_api),
                    new NativeLogSink(_api));
                ScriptHost.Attach(world);

                _assemblyPath = assemblyPath ?? "";
                if (!string.IsNullOrEmpty(_assemblyPath))
                {
                    if (!_types.Rebuild(_assemblyPath, out string err))
                    {
                        _lastError = err;
                        // 程序集加载失败**不**让宿主整体失败：世界已挂载，
                        // 引擎侧的 ManagedComponent 会因为找不到类型而报错，
                        // 但那比"整个脚本系统不可用"好定位。
                        return false;
                    }
                }

                _ready = true;
                Log(ScriptLogLevel.Info,
                    $"C# 脚本宿主就绪：{_types.Count} 个脚本类型（{_assemblyPath}）");
                return true;
            });
        }

        /// <summary>
        /// 热重载：清实例 → 卸载/重载程序集 → 重建类型表。
        /// </summary>
        /// <remarks>
        /// **调用顺序是引擎的责任**（<c>ScriptBridge::ReloadWithSceneBarrier</c>
        /// 已经编排好）：先让所有 <c>ManagedComponent</c> 释放实例，
        /// 再调这里。这里额外 <c>_instances.Clear()</c> 是最后一道保险 ——
        /// 万一引擎漏了某个组件，至少 GCHandle 不会泄漏并钉死 ALC。
        /// </remarks>
        internal bool Reload(string? assemblyPath)
        {
            return Guard(() =>
            {
                // ① 释放全部托管实例（GCHandle）——不释放会让 ALC 永远无法回收
                _instances.Clear();

                // ② 卸载旧程序集 + 加载新的
                string path = string.IsNullOrEmpty(assemblyPath) ? _assemblyPath : assemblyPath!;
                if (!_types.Rebuild(path, out string err))
                {
                    _lastError = err;
                    Log(ScriptLogLevel.Error, $"热重载失败：{err}");
                    return false;
                }

                // `Rebuild` 成功但带 err = **有类型扫到了、但有异常/可疑情况**。
                // 必须记下来：早先这里忽略了 err，于是"程序集加载成功但扫出
                // 0 个脚本类型"这种情况完全没有输出，调用方只看到"类型数 0"，
                // 无从判断是"项目里真的没脚本"还是"扫描坏了"。
                if (!string.IsNullOrEmpty(err))
                {
                    _lastError = err;
                    Log(ScriptLogLevel.Warning, $"脚本程序集已加载但有异常：{err}");
                }

                _assemblyPath = path;
                Log(ScriptLogLevel.Info, $"C# 脚本热重载完成：{_types.Count} 个脚本类型");
                return true;
            });
        }

        /// <summary>
        /// 取某个类型的描述符 JSON（<c>Host_GetTypeDescriptor</c> 的实现）。
        /// </summary>
        internal string GetTypeDescriptor(int index)
        {
            ScriptTypeEntry? entry = _types.Get(index);
            if (entry is null) return "";
            return Guard(() => DescriptorJson.Build(entry), "{}");
        }

        /// <summary>创建一个脚本实例（<c>Host_CreateInstance</c> 的实现）。</summary>
        internal ulong CreateInstance(int typeIndex, ulong componentUuid, ulong ownerHandle)
        {
            return Guard(() =>
            {
                ScriptTypeEntry? entry = _types.Get(typeIndex);
                if (entry is null)
                {
                    _lastError = $"脚本类型下标越界：{typeIndex}（共 {_types.Count} 个）";
                    return 0UL;
                }

                // 用 Activator 而不是 new T()：类型在运行期才知道。
                // 目标类型必须有无参构造——ScriptBehaviour 派生类通常有，
                // 若用户写了带参构造会在这里失败，报错要明确。
                object? obj;
                try
                {
                    obj = Activator.CreateInstance(entry.Descriptor.ScriptType);
                }
                catch (MissingMethodException)
                {
                    _lastError =
                        $"脚本类型 {entry.Descriptor.QualifiedName} 没有无参构造 —— " +
                        "脚本组件必须能无参实例化（引擎按类型名创建，无法传参）。";
                    Log(ScriptLogLevel.Error, _lastError);
                    return 0UL;
                }

                if (obj is not ScriptBehaviour script)
                {
                    _lastError = $"脚本类型 {entry.Descriptor.QualifiedName} 不是 ScriptBehaviour 派生";
                    Log(ScriptLogLevel.Error, _lastError);
                    return 0UL;
                }

                // 组件身份：用引擎给的 uuid，**不要另发一套**。
                // 否则 ComponentRef<T> 的引用解析会两套 ID 并存。
                script.Uuid = componentUuid;

                ulong handle = _instances.Add(script, componentUuid);

                // OnCreate 在这里调：实例刚建好、owner 已绑定，但还没进场景。
                // 与 C++ Component::onCreate 的时机一致。
                ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnCreate), script.OnCreate);
                return handle;
            });
        }

        /// <summary>销毁实例（<c>Host_DestroyInstance</c>）。</summary>
        internal void DestroyInstance(ulong handle)
        {
            Guard(() =>
            {
                ScriptInstanceEntry? entry = _instances.Get(handle);
                if (entry is null) return;   // 失效句柄：静默 no-op

                // 注意：**不在这里调 OnDestroy** —— 引擎侧
                // ManagedComponent::onDestroy 已经转发过 SHIT_HOOK_DESTROY。
                // 这里再调会执行两遍（脚本的清理逻辑跑两次，可能 double-free
                // 它自己持有的原生资源）。这里只释放引用。
                _instances.Remove(handle);
            });
        }

        /// <summary>派发钩子（<c>Script_Invoke</c>）。</summary>
        internal void Invoke(ulong handle, int hook, float number, ulong other, string? text)
        {
            Guard(() =>
            {
                ScriptInstanceEntry? entry = _instances.Get(handle);
                if (entry is null) return;
                ScriptBehaviour script = entry.Instance;
                if (script.IsDisabledByHost) return;   // 熔断后不再派发

                switch ((ScriptHook)hook)
                {
                case ScriptHook.Create:
                    // OnCreate 在 CreateInstance 里已调过；重复调用会让初始化跑两遍
                    break;

                case ScriptHook.Attach:
                    ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnAttach), script.OnAttach);
                    break;

                case ScriptHook.Start:
                    script.IsStarted = true;
                    ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnStart), script.OnStart);
                    break;

                case ScriptHook.FixedUpdate:
                    ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnFixedUpdate), number,
                        dt => script.OnFixedUpdate(dt));
                    break;

                case ScriptHook.Update:
                    ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnUpdate), script.OnUpdate);
                    break;

                case ScriptHook.Detach:
                    ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnDetach), script.OnDetach);
                    break;

                case ScriptHook.Destroy:
                    ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnDestroy), script.OnDestroy);
                    break;

                case ScriptHook.CollisionEnter:
                    InvokeCollision(script, other, static (s, o) => s.OnCollisionEnter(o));
                    break;

                case ScriptHook.CollisionStay:
                    InvokeCollision(script, other, static (s, o) => s.OnCollisionStay(o));
                    break;

                case ScriptHook.CollisionExit:
                    InvokeCollision(script, other, static (s, o) => s.OnCollisionExit(o));
                    break;

                case ScriptHook.AfterDeserialize:
                    ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnAfterDeserialize),
                        script.OnAfterDeserialize);
                    break;

                case ScriptHook.FieldChanged:
                    string member = text ?? "";
                    ScriptDispatcher.Invoke(script, nameof(ScriptBehaviour.OnFieldChanged), member,
                        name => script.OnFieldChanged(name));
                    break;

                default:
                    // 未知钩子编号（引擎比宿主新）：静默忽略。
                    // 报错会让"新引擎 + 旧宿主"每帧刷一条日志。
                    break;
                }
            });
        }

        private static void InvokeCollision(ScriptBehaviour script, ulong otherHandle,
                                            Action<ScriptBehaviour, GameObject> hook)
        {
            // 句柄可能已失效（对方在本帧稍早被销毁）——构造出的 GameObject
            // 会 IsValid == false，脚本里的访问退化为中性值。**不跳过调用**：
            // 脚本需要知道"碰撞结束了"，而不是"这次回调神秘消失"。
            var other = new GameObject(otherHandle);
            ScriptDispatcher.Invoke(script, "OnCollision", other, o => hook(script, o));
        }

        /// <summary>读字段（<c>Script_ReadField</c>）。</summary>
        internal string ReadField(ulong handle, string memberName)
        {
            return Guard(() =>
            {
                ScriptInstanceEntry? entry = _instances.Get(handle);
                if (entry is null) return "";

                ExportedMember? member = FindMember(entry.Instance.GetType(), memberName);
                if (member is null) return "";

                FieldValue value = member.Read(entry.Instance);
                return FieldJson.ToJson(value) ?? "";
            }, "");
        }

        /// <summary>写字段（<c>Script_WriteField</c>）。</summary>
        internal bool WriteField(ulong handle, string memberName, string? json)
        {
            return Guard(() =>
            {
                ScriptInstanceEntry? entry = _instances.Get(handle);
                if (entry is null) return false;

                ExportedMember? member = FindMember(entry.Instance.GetType(), memberName);
                if (member is null) return false;

                FieldValue value = FieldJson.FromJson(member.Kind, json);
                if (value.Kind == FieldKind.Unknown) return false;

                bool ok = member.Write(entry.Instance, value);
                if (ok)
                {
                    // 检查器直写字段绕过了属性 setter，脚本需要同步引擎状态
                    //（与 C++ 侧 Component::onFieldChanged 同义）。
                    ScriptDispatcher.Invoke(entry.Instance, nameof(ScriptBehaviour.OnFieldChanged),
                        memberName, name => entry.Instance.OnFieldChanged(name));
                }

                return ok;
            });
        }

        /// <summary>实例是否存活（<c>Script_IsAlive</c>）。</summary>
        internal bool IsAlive(ulong handle) => _instances.Get(handle) is not null;

        // ── 内部辅助 ────────────────────────────────

        /// <summary>
        /// 按成员名找 <see cref="ExportedMember"/>。
        /// </summary>
        /// <remarks>
        /// 每次现扫而不是缓存：`ExportScanner.Scan` 本身不贵（一个类型几十个成员），
        /// 而缓存要跟着热重载失效 —— 那是额外的一份状态，且漏失效就是读旧数据。
        /// 这条路径只在检查器回读/场景存盘时走，不在每帧热路径上。
        /// </remarks>
        private static ExportedMember? FindMember(Type scriptType, string memberName)
        {
            if (string.IsNullOrEmpty(memberName)) return null;
            ScriptTypeDescriptor descriptor = ExportScanner.Scan(scriptType);
            foreach (ExportedMember m in descriptor.Members)
            {
                if (string.Equals(m.Name, memberName, StringComparison.Ordinal)) return m;
            }

            return null;
        }

        private string ReadSceneName()
        {
            return Utf8.Read((buffer, cap) => _api.Scene_GetName is null ? 0 : _api.Scene_GetName(buffer, cap));
        }

        private static void Log(ScriptLogLevel level, string message)
        {
            // 宿主自己的日志也走引擎 sink（编辑器日志面板可见）。
            // 未挂载时（Initialize 早期）退回 Trace，绝不抛。
            //
            // 用 `CurrentOrNull` 而不是 `ScriptHost.Log`：后者在未挂载时抛
            // InvalidOperationException，而这里恰恰可能是"挂载前"的日志路径。
            ScriptWorld? world = ScriptHost.CurrentOrNull;
            if (world is not null)
            {
                world.Log.Log(level, message);
            }
            else
            {
                System.Diagnostics.Trace.WriteLine(message);
            }
        }

        /// <summary>
        /// 线程断言 + 异常兜底包装。
        /// </summary>
        [System.Diagnostics.CodeAnalysis.SuppressMessage(
            "Design",
            "CA1031:Do not catch general exception types",
            Justification = "捕获全部异常是**唯一正确的**实现：本类是 C ABI 的实现，" +
                            "托管异常穿越 P/Invoke 边界等于进程崩溃。这里刻意不区分异常类型，" +
                            "改用『记日志 + 返回中性值』处理（见类文档与 ARCHITECTURE_ROADMAP.md 附录）。")]
        private T Guard<T>(Func<T> body, T fallback = default!)
        {
            if (Environment.CurrentManagedThreadId != _mainThreadId)
            {
                // 引擎是同步单线程模型；从工作线程调进来是未定义行为。
                // 这里明确拒绝而不是"碰运气跑一下"——数据竞争在单线程引擎里
                // 几乎无法复现，一旦发生就是随机崩溃。
                _lastError = "脚本宿主被从非主线程调用（引擎要求全部调用在主线程）";
                return fallback;
            }

            try
            {
                return body();
            }
            catch (Exception ex)
            {
                // 托管异常绝不外泄（跨 P/Invoke = 进程崩溃）。
                _lastError = ex.Message;
                System.Diagnostics.Trace.WriteLine($"[ShitScriptHost] 内部异常：{ex}");
                return fallback;
            }
        }

        private void Guard(Action body)
        {
            Guard<bool>(() =>
            {
                body();
                return true;
            });
        }
    }

    /// <summary>
    /// <c>ShitScriptHook</c> 的托管镜像 —— 数值是跨语言二进制契约。
    /// </summary>
    /// <remarks>
    /// 与 <c>Engine/include/ShitEngine/CApi/ShitScriptHostApi.h</c> 的
    /// <c>ShitScriptHook</c> **逐项对应**。数值不可重排：引擎按编号派发，
    /// 串一个号就是"OnUpdate 里跑了 OnFixedUpdate 的代码"——不崩溃，行为全错。
    /// <c>CrossLanguageContractTests</c> 逐个写死这些数字钉住它。
    /// </remarks>
    internal enum ScriptHook
    {
        Create = 0,
        Attach = 1,
        Start = 2,
        FixedUpdate = 3,
        Update = 4,
        Detach = 5,
        Destroy = 6,
        CollisionEnter = 7,
        CollisionStay = 8,
        CollisionExit = 9,
        AfterDeserialize = 10,
        FieldChanged = 11,
    }

    /// <summary>
    /// 类型描述符的 JSON 序列化 —— <c>Host_GetTypeDescriptor</c> 的产出。
    /// </summary>
    /// <remarks>
    /// 形状见 <c>ShitScriptHostApi.h</c> 末尾的「类型描述符 JSON 契约」。
    /// 引擎侧 <c>ScriptBridge::registerManagedTypes</c> 按同一份契约解析，
    /// 缺字段一律按默认值处理（热重载/版本漂移时必须降级而不是失败）。
    /// </remarks>
    internal static class DescriptorJson
    {
        internal static string Build(ScriptTypeEntry entry)
        {
            ScriptTypeDescriptor d = entry.Descriptor;
            var sb = new StringBuilder(256);
            sb.Append('{');
            AppendString(sb, "name", d.Name).Append(',');
            AppendString(sb, "qualifiedName", d.QualifiedName).Append(',');
            AppendString(sb, "displayName", d.DisplayName).Append(',');
            AppendString(sb, "category", d.Category).Append(',');
            sb.Append("\"allowMultiple\":").Append(d.AllowMultiple ? "true" : "false").Append(',');
            sb.Append("\"members\":[");
            for (int i = 0; i < d.Members.Count; ++i)
            {
                if (i > 0) sb.Append(',');
                AppendMember(sb, d.Members[i]);
            }

            sb.Append("]}");
            return sb.ToString();
        }

        private static void AppendMember(StringBuilder sb, ExportedMember m)
        {
            sb.Append('{');
            AppendString(sb, "name", m.Name).Append(',');
            // kind / elementKind / assetType 是**跨语言二进制契约**，写数字不写名字
            sb.Append("\"kind\":").Append((int)m.Kind).Append(',');
            sb.Append("\"elementKind\":").Append((int)m.ElementKind).Append(',');
            AppendString(sb, "elementTypeName", m.ElementTypeName).Append(',');
            // refType：ComponentRef<T> 的目标类型裸名（来自 ExportScanner）。
            AppendString(sb, "refType", m.RefTypeName).Append(',');
            sb.Append("\"meta\":{");
            AppendString(sb, "displayName", m.Meta.DisplayName).Append(',');
            AppendString(sb, "tooltip", m.Meta.Tooltip).Append(',');
            sb.Append("\"min\":").Append(Number(m.Meta.Min)).Append(',');
            sb.Append("\"max\":").Append(Number(m.Meta.Max)).Append(',');
            sb.Append("\"step\":").Append(Number(m.Meta.Step)).Append(',');
            AppendString(sb, "category", m.Meta.Category).Append(',');
            sb.Append("\"readOnly\":").Append(m.Meta.ReadOnly ? "true" : "false").Append(',');
            sb.Append("\"serializeAlways\":").Append(m.Meta.SerializeAlways ? "true" : "false").Append(',');
            AppendString(sb, "unit", m.Meta.Unit).Append(',');
            sb.Append("\"assetType\":").Append((int)m.Meta.AssetType);
            sb.Append("}}");
        }

        private static StringBuilder AppendString(StringBuilder sb, string key, string? value)
        {
            sb.Append('"').Append(key).Append("\":");
            AppendQuoted(sb, value);
            return sb;
        }

        private static void AppendQuoted(StringBuilder sb, string? value)
        {
            sb.Append('"');
            foreach (char c in value ?? "")
            {
                switch (c)
                {
                case '"': sb.Append("\\\""); break;
                case '\\': sb.Append("\\\\"); break;
                case '\n': sb.Append("\\n"); break;
                case '\r': sb.Append("\\r"); break;
                case '\t': sb.Append("\\t"); break;
                default:
                    if (c < ' ') sb.Append("\\u").Append(((int)c).ToString("x4", CultureInfo.InvariantCulture));
                    else sb.Append(c);
                    break;
                }
            }

            sb.Append('"');
        }

        private static string Number(float v)
        {
            if (float.IsNaN(v) || float.IsInfinity(v)) return "0";
            return v.ToString("R", CultureInfo.InvariantCulture);
        }
    }
}
