using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

using ShitEngine.Reflection;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// 一个已注册的托管脚本类型 —— 引擎侧 <c>TypeInfo</c> 的托管来源。
    /// </summary>
    internal sealed class ScriptTypeEntry
    {
        /// <summary>扫描结果（成员表、显示名、分组…）。</summary>
        internal ScriptTypeDescriptor Descriptor { get; }

        /// <summary>枚举下标（宿主内部编号，引擎按它寻址）。</summary>
        internal int Index { get; }

        internal ScriptTypeEntry(int index, ScriptTypeDescriptor descriptor)
        {
            Index = index;
            Descriptor = descriptor;
        }
    }

    /// <summary>
    /// 一个存活的脚本实例。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么用 <see cref="GCHandleType.Normal"/>（强引用）而不是 Weak。</b>
    /// 用弱引用的话，C++ 侧还持有代理组件时 C# 对象可能已被 GC 回收 ——
    /// 那是 UAF（引擎调 <c>Script_Invoke</c> 时拿到已回收对象）。
    /// 强引用让"只要代理还在，脚本对象就在"，由 <c>Host_DestroyInstance</c>
    /// 显式释放（对应 C++ 侧 <c>ManagedComponent::onDestroy</c> / 析构）。
    /// <c>ARCHITECTURE_ROADMAP.md</c> 附录把这条列为必须：**绝不**用 Weak。
    /// </para>
    /// </remarks>
    internal sealed class ScriptInstanceEntry
    {
        /// <summary>脚本对象（强引用由 <see cref="Handle"/> 维持）。</summary>
        internal ScriptBehaviour Instance { get; }

        /// <summary>GCHandle（<see cref="GCHandleType.Normal"/>）。</summary>
        internal GCHandle Handle { get; }

        /// <summary>引擎侧组件 UUID（托管侧 <c>Component.Uuid</c> 用它）。</summary>
        internal ulong ComponentUuid { get; }

        internal ScriptInstanceEntry(ScriptBehaviour instance, GCHandle handle, ulong componentUuid)
        {
            Instance = instance;
            Handle = handle;
            ComponentUuid = componentUuid;
        }
    }

    /// <summary>
    /// 脚本实例表 —— 句柄 ↔ 托管对象的唯一映射。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>句柄单调递增、永不复用。</b> 与引擎的 <c>ShitGameObject</c> /
    /// <c>ShitComponent</c> 同一条纪律：若句柄复用，一个已销毁脚本的旧句柄
    /// 会静默指向另一份新实例 —— 所有调用都"成功"但语义全错。这是本项目
    /// 在 <c>typeId</c> / <c>uuid</c> 上已经确立的原则。
    /// </para>
    /// <para>
    /// <b>为什么用字典而不是数组下标。</b> 实例会被销毁（句柄留空洞），
    /// 数组下标就是句柄的话必然复用。用字典 + 单调计数器，空洞永远空着 ——
    /// 代价是几十字节的字典开销，换来"旧句柄永远失效"这个硬保证。
    /// </para>
    /// </remarks>
    internal sealed class ScriptInstanceTable
    {
        private readonly Dictionary<ulong, ScriptInstanceEntry> _entries = new();
        private ulong _nextHandle = 1;   // 0 保留为"无效"

        /// <summary>当前存活实例数。</summary>
        internal int Count => _entries.Count;

        /// <summary>登记一个实例并分配新句柄。</summary>
        internal ulong Add(ScriptBehaviour instance, ulong componentUuid)
        {
            ulong handle = _nextHandle++;
            // 计数器回绕保护：理论上 2^64 次创建才会发生，但真发生了就会
            // 复用句柄（灾难）。这里宁可拒绝创建也不复用。
            if (handle == 0)
            {
                _nextHandle = 1;
                throw new InvalidOperationException("脚本实例句柄耗尽（计数器回绕）。");
            }

            GCHandle gc = GCHandle.Alloc(instance, GCHandleType.Normal);
            _entries[handle] = new ScriptInstanceEntry(instance, gc, componentUuid);
            return handle;
        }

        /// <summary>按句柄取实例；失效句柄返回 <see langword="null"/>。</summary>
        internal ScriptInstanceEntry? Get(ulong handle) =>
            _entries.TryGetValue(handle, out ScriptInstanceEntry? entry) ? entry : null;

        /// <summary>销毁实例并释放 GCHandle；失效句柄是静默 no-op。</summary>
        /// <returns>成功销毁返回 <see langword="true"/>。</returns>
        internal bool Remove(ulong handle)
        {
            if (!_entries.TryGetValue(handle, out ScriptInstanceEntry? entry)) return false;
            _entries.Remove(handle);
            // GCHandle 必须 Free：不释放会让 C# 对象（连同闭包、事件订阅）
            // 永远活着，ALC 卸载时更会钉死整个程序集。
            if (entry.Handle.IsAllocated) entry.Handle.Free();
            return true;
        }

        /// <summary>销毁全部实例（热重载/卸载前）。</summary>
        internal void Clear()
        {
            foreach (ScriptInstanceEntry entry in _entries.Values)
            {
                if (entry.Handle.IsAllocated) entry.Handle.Free();
            }

            _entries.Clear();
            // 刻意**不**重置 _nextHandle：热重载后旧句柄必须继续失效。
            // 重置会让"重载前拿到的句柄"在重载后指向新实例 —— 静默串身份。
        }
    }
}
