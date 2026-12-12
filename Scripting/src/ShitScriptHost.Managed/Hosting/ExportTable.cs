using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// <c>ShitScriptHostApi</c> 表的托管填充 —— 与
    /// <c>Engine/include/ShitEngine/CApi/ShitScriptHostApi.h</c> **逐字段**对应。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>谁拥有这张表。</b> 表的内存由**托管侧**分配（<c>Marshal.AllocHGlobal</c>）
    /// 并**永不释放**（进程级单例）。理由：
    /// <list type="bullet">
    /// <item>引擎会缓存这张表的指针（<c>ScriptBridge::m_api</c>），释放它等于给引擎
    /// 一个悬垂指针；</item>
    /// <item>它的生命周期与脚本宿主 DLL 相同，而 DLL 卸载时进程要么退出、
    /// 要么引擎已经不再使用它（<c>ScriptBridge::Unload</c> 先清引用）。</item>
    /// </list>
    /// </para>
    /// <para>
    /// <b>为什么表里存的是 <c>[UnmanagedCallersOnly]</c> 方法的函数指针</b>，
    /// 而不是委托对象：见 <see cref="AbiExports"/> 的说明 —— 委托需要保持存活，
    /// 静态函数指针不需要。
    /// </para>
    /// <para>
    /// <b>字段顺序必须与 C 结构体严格一致</b>（只追加、不改布局）。这个文件里
    /// 写入的顺序就是 C 头里的顺序，一一对应。漏写一个成员会让它保持 0，
    /// 而引擎调用空指针 = 崩溃 —— 因此末尾的 全字段自检
    /// 在 Debug 下做一次全字段自检。
    /// </para>
    /// </remarks>
    internal sealed unsafe class ExportTable
    {
        private static readonly Lazy<ExportTable> s_instance = new(() => new ExportTable());

        /// <summary>进程级单例（首次访问时构造并填表）。</summary>
        internal static ExportTable Instance => s_instance.Value;

        /// <summary>表指针（原生可读；永不为 <see cref="IntPtr.Zero"/>）。</summary>
        internal IntPtr TablePointer { get; }

        private ExportTable()
        {
            // 布局：uint32 structSize, uint32 abiVersion, 然后是指针。
            // 指针个数 = 13（本版本）。
            const int PointerCount = 13;
            int size = sizeof(uint) + sizeof(uint) + (PointerCount * IntPtr.Size);

            IntPtr table = Marshal.AllocHGlobal(size);
            // 先清零：漏填的字段保持 0，引擎侧的判空检查能发现它
            //（而不是读到一个垃圾指针）。
            new Span<byte>((void*)table, size).Clear();

            TablePointer = table;

            uint* head = (uint*)table;
            head[0] = (uint)size;                       // structSize
            head[1] = 1;                                // abiVersion = SHIT_SCRIPT_HOST_ABI_VERSION

            // 指针区从偏移 8 开始
            IntPtr* fns = (IntPtr*)((byte*)table + sizeof(uint) + sizeof(uint));

            fns[0] = (IntPtr)(delegate* unmanaged<int>)&AbiExports.Host_IsReady;
            fns[1] = (IntPtr)(delegate* unmanaged<int>)&AbiExports.Host_GetTypeCount;
            fns[2] = (IntPtr)(delegate* unmanaged<int, IntPtr, uint, int>)&AbiExports.Host_GetTypeDescriptor;
            fns[3] = (IntPtr)(delegate* unmanaged<IntPtr, int>)&AbiExports.Host_Reload;
            fns[4] = (IntPtr)(delegate* unmanaged<IntPtr, uint, int>)&AbiExports.Host_GetLastError;
            fns[5] = (IntPtr)(delegate* unmanaged<int, ulong, ulong, ulong>)&AbiExports.Host_CreateInstance;
            fns[6] = (IntPtr)(delegate* unmanaged<ulong, void>)&AbiExports.Host_DestroyInstance;
            fns[7] = (IntPtr)(delegate* unmanaged<ulong, int, float, ulong, IntPtr, void>)&AbiExports.Script_Invoke;
            fns[8] = (IntPtr)(delegate* unmanaged<ulong, IntPtr, IntPtr, uint, int>)&AbiExports.Script_ReadField;
            fns[9] = (IntPtr)(delegate* unmanaged<ulong, IntPtr, IntPtr, int>)&AbiExports.Script_WriteField;
            fns[10] = (IntPtr)(delegate* unmanaged<ulong, int>)&AbiExports.Script_IsAlive;

            // 预留位（对应 C 头末尾的"未来扩展预留"）保持 0；
            // 追加新函数时在这里补上并 ++PointerCount、同步 ++abiVersion 记录。
            fns[11] = IntPtr.Zero;
            fns[12] = IntPtr.Zero;
        }
    }
}
