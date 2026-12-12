using System;
using System.Runtime.InteropServices;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// C ABI 入口 —— 原生 shim 通过 <c>hdt_load_assembly_and_get_function_pointer</c>
    /// 拿到的就是这里的 <see cref="Bootstrap"/>。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>职责边界</b>：本类只做三件事 —— 取引擎函数表、构造
    /// <see cref="ScriptHostCore"/>、把它的方法包成 <c>[UnmanagedCallersOnly]</c>
    /// 静态函数。所有真正的逻辑在 <see cref="ScriptHostCore"/> 里（可单测）。
    /// </para>
    /// <para>
    /// <b>为什么用 <c>[UnmanagedCallersOnly]</c> 而不是
    /// <c>Marshal.GetFunctionPointerForDelegate</c>。</b> 后者要求**保持委托实例存活**
    /// （否则 GC 回收后原生侧调到的就是已释放的跳板），因此必须额外维护一张
    /// "永不释放的委托表"。<c>[UnmanagedCallersOnly]</c> 是编译期生成的静态
    /// 函数指针，没有 GC 生命周期问题 —— 少一类崩溃。
    /// </para>
    /// <para>
    /// <b>字符串参数一律 <see cref="IntPtr"/>（UTF-8 char*）</b>：
    /// <c>[UnmanagedCallersOnly]</c> 方法不能用 <c>string</c>（CLR 无法在没有
    /// 托管线程上下文的情况下封送），必须自己从指针解 UTF-8。
    /// </para>
    /// </remarks>
    internal static unsafe class AbiExports
    {
        private static ScriptHostCore? s_core;

        /// <summary>
        /// 托管引导入口 —— 原生 shim 在 CLR 启动后调用它。
        /// </summary>
        /// <param name="requestedAbiVersion">引擎编译时的反向 ABI 版本。</param>
        /// <returns>已填好的 <c>ShitScriptHostApi</c> 表指针；失败返回 <see cref="IntPtr.Zero"/>。</returns>
        /// <remarks>
        /// 返回的表由**原生 shim** 拥有（它分配、它填充、它保活）；本方法只负责
        /// 把每个成员的函数指针交给 shim。这样表的生命周期与 DLL 一致，
        /// 不存在"托管堆上的表被 GC 移动"的问题。
        ///
        /// 返回值约定：返回 0 表示"托管侧没起来"，shim 据此让
        /// <c>Shit_CreateScriptHostApi</c> 返回 NULL（引擎按"脚本不可用"处理）。
        /// </remarks>
        [UnmanagedCallersOnly]
        [System.Diagnostics.CodeAnalysis.SuppressMessage(
            "Design",
            "CA1031:Do not catch general exception types",
            Justification = "这是原生 shim 调进来的**唯一**入口：托管异常穿越 " +
                            "P/Invoke 边界等于进程崩溃。引导阶段任何异常都只能吞掉并返回 0。")]
        public static IntPtr Bootstrap(uint requestedAbiVersion)
        {
            try
            {
                // 取引擎函数表（引擎必须已加载且 Game::Init 已跑）
                EngineApi? api = EngineApi.Create(requestedAbiVersion);
                if (api is null) return IntPtr.Zero;

                s_core = new ScriptHostCore(api);

                // 共享程序集（ShitEngine.Scripting）的查找目录 = **宿主 DLL 所在目录**。
                // 必须优先用宿主那一份：脚本目录里通常也有一份拷贝（dotnet build
                // 会把它拷到输出目录），但那份若被加载会得到**第二个**
                // ScriptBehaviour 类型身份 —— 于是 IsAssignableFrom 全 false、
                // 所有脚本类型都扫不出来，且没有任何报错。
                //
                // 宿主程序集自己的位置就是它的 BaseDirectory。
                ScriptLoadContext.SetSharedDirectory(AppContext.BaseDirectory);

                // **不在这里加载脚本程序集**：宿主是通用的，它不知道引擎要跑
                // 哪个项目的脚本。启动时只建世界（挂载四个后端），程序集路径
                // 由引擎随后调 `Host_Reload` 传进来（见 ScriptBridge::Load 的说明）。
                //
                // 早先试过用环境变量把路径塞进来，结果 `Host_GetTypeCount()`
                // 恒为 0 —— 引擎看着"加载成功"，实际一个脚本类型都没有。
                // 隐式通道在这里是错的：程序集路径是引擎的显式信息。
                s_core.Initialize("");

                return ExportTable.Instance.TablePointer;
            }
            catch (Exception ex)
            {
                // 引导阶段失败：绝不能抛回原生（会直接杀进程）
                System.Diagnostics.Trace.WriteLine($"[ShitScriptHost] Bootstrap 失败：{ex}");
                return IntPtr.Zero;
            }
        }

        /// <summary>
        /// 引擎侧可取的 <see cref="ScriptHostCore"/>（测试用；未引导时为 null）。
        /// </summary>
        internal static ScriptHostCore? Core => s_core;

        // ── 以下为 [UnmanagedCallersOnly] 导出（由 ExportTable 取函数指针）──

        [UnmanagedCallersOnly]
        internal static int Host_IsReady() => s_core?.IsReady == true ? 1 : 0;

        [UnmanagedCallersOnly]
        internal static int Host_GetTypeCount() => s_core?.TypeCount ?? 0;

        [UnmanagedCallersOnly]
        internal static int Host_GetTypeDescriptor(int typeIndex, IntPtr buffer, uint capacity)
        {
            if (s_core is null) return WriteString("", buffer, capacity);
            return WriteString(s_core.GetTypeDescriptor(typeIndex), buffer, capacity);
        }

        [UnmanagedCallersOnly]
        internal static int Host_Reload(IntPtr utf8AssemblyPath)
        {
            if (s_core is null) return 0;
            string? path = ReadUtf8(utf8AssemblyPath);
            return s_core.Reload(path) ? 1 : 0;
        }

        [UnmanagedCallersOnly]
        internal static int Host_GetLastError(IntPtr buffer, uint capacity)
        {
            return WriteString(s_core?.LastError ?? "", buffer, capacity);
        }

        [UnmanagedCallersOnly]
        internal static ulong Host_CreateInstance(int typeIndex, ulong componentUuid, ulong ownerHandle)
        {
            if (s_core is null) return 0;
            return s_core.CreateInstance(typeIndex, componentUuid, ownerHandle);
        }

        [UnmanagedCallersOnly]
        internal static void Host_DestroyInstance(ulong script)
        {
            s_core?.DestroyInstance(script);
        }

        [UnmanagedCallersOnly]
        internal static void Script_Invoke(ulong script, int hook, float number, ulong other, IntPtr text)
        {
            s_core?.Invoke(script, hook, number, other, ReadUtf8(text));
        }

        [UnmanagedCallersOnly]
        internal static int Script_ReadField(ulong script, IntPtr memberName, IntPtr buffer, uint capacity)
        {
            if (s_core is null) return WriteString("", buffer, capacity);
            string name = ReadUtf8(memberName) ?? "";
            return WriteString(s_core.ReadField(script, name), buffer, capacity);
        }

        [UnmanagedCallersOnly]
        internal static int Script_WriteField(ulong script, IntPtr memberName, IntPtr json)
        {
            if (s_core is null) return 0;
            string name = ReadUtf8(memberName) ?? "";
            return s_core.WriteField(script, name, ReadUtf8(json)) ? 1 : 0;
        }

        [UnmanagedCallersOnly]
        internal static int Script_IsAlive(ulong script) => s_core?.IsAlive(script) == true ? 1 : 0;

        // ── 字符串辅助 ──────────────────────────────

        /// <summary>从原生 UTF-8 指针读字符串（null → null）。</summary>
        private static string? ReadUtf8(IntPtr ptr)
        {
            if (ptr == IntPtr.Zero) return null;
            return Marshal.PtrToStringUTF8(ptr);
        }

        /// <summary>
        /// 按 C ABI 的两趟协议写字符串输出。
        /// </summary>
        /// <returns>完整内容的 UTF-8 字节数（不含 NUL）；与 <c>ShitApi.h</c> 的约定一致。</returns>
        /// <remarks>
        /// 与 C++ 侧 <c>CopyString</c> 的行为对齐：
        /// <list type="bullet">
        /// <item><c>buffer == 0</c> 或 <c>capacity == 0</c> 是合法调用，仅查长度；</item>
        /// <item>容量不足时写 <c>capacity - 1</c> 字节 + NUL，并在 **UTF-8 码点边界截断**；</item>
        /// <item>返回值恒为完整长度（调用方据此判断是否拿全）。</item>
        /// </list>
        /// 码点边界截断是必须的：对象名大量是中文，切半个字符会让编辑器显示成乱码方块。
        /// </remarks>
        private static int WriteString(string? value, IntPtr buffer, uint capacity)
        {
            string s = value ?? "";
            byte[] bytes = System.Text.Encoding.UTF8.GetBytes(s);
            int fullLength = bytes.Length;

            if (buffer == IntPtr.Zero || capacity == 0) return fullLength;

            // 可写字节数 = capacity - 1（留 NUL）
            int writable = (int)capacity - 1;
            if (writable <= 0)
            {
                unsafe { ((byte*)buffer)[0] = 0; }
                return fullLength;
            }

            int count = Math.Min(writable, fullLength);
            // 回退到 UTF-8 码点边界：不能把多字节序列切一半。
            //
            // 循环条件必须是 `count < fullLength`：`count == fullLength` 时
            // `bytes[count]` 已经越界（这是真实的崩溃，不是理论风险 ——
            // 短字符串 + 大缓冲区恰好走不到，但"恰好"不是正确性）。
            while (count > 0 && count < fullLength && (bytes[count] & 0xC0) == 0x80) --count;

            unsafe
            {
                byte* dest = (byte*)buffer;
                for (int i = 0; i < count; ++i) dest[i] = bytes[i];
                dest[count] = 0;
            }

            return fullLength;
        }
    }
}
