using System;
using System.Runtime.InteropServices;
using System.Text;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// 跨语言字符串封送 —— C ABI 的"两趟协议"客户端实现。
    /// </summary>
    /// <remarks>
    /// <para>
    /// C 侧的字符串约定（<c>ShitApi.h</c> 有完整说明）：
    /// <list type="number">
    /// <item>引擎**从不**返回需要调用方释放的指针（跨 CRT / 跨 GC 堆释放是崩溃级错误）；</item>
    /// <item>输出走调用方缓冲区，返回值是**完整内容的字节数**；</item>
    /// <item>容量不足时在 UTF-8 码点边界截断（绝不切半个汉字）。</item>
    /// </list>
    /// 因此读取任何字符串都要两趟：先问长度、再按长度取。
    /// </para>
    /// <para>
    /// <b>为什么本文件是全项目唯一允许直接调 <c>Marshal.AllocHGlobal</c> 的地方。</b>
    /// 输入字符串（C# → C）必须用**非托管**内存：C 侧会立即拷贝，但传参期间
    /// 那个指针必须有效，而 <see cref="string"/> 本身不能被固定成
    /// <c>char*</c>。这里用一个进程级复用的缓冲区，见 <see cref="Utf8Scope"/>。
    /// </para>
    /// </remarks>
    internal static class Utf8
    {
        /// <summary>
        /// 把 C# 字符串转成非托管 UTF-8（调用方负责释放）。
        /// </summary>
        /// <param name="value">字符串；<see langword="null"/> 视为空串。</param>
        /// <returns>NUL 结尾的非托管 UTF-8 指针。</returns>
        /// <remarks>
        /// 用 <see cref="Marshal.AllocHGlobal(int)"/> + <c>Encoding.UTF8</c> 手工拷贝，
        /// 而不是 <c>Marshal.StringToHGlobalAnsi</c>：后者在非 Windows 平台用
        /// ANSI 代码页（不是 UTF-8），中文对象名会变成问号。这个差异只在
        /// Linux/macOS 暴露 —— 也就是说在本机测不出来。
        /// </remarks>
        internal static IntPtr AllocUtf8(string? value)
        {
            string s = value ?? "";
            // 计算 UTF-8 字节数（不含 NUL），再 +1 给 NUL
            int byteCount = Encoding.UTF8.GetByteCount(s);
            IntPtr ptr = Marshal.AllocHGlobal(byteCount + 1);
            unsafe
            {
                byte* dest = (byte*)ptr;
                fixed (char* src = s)
                {
                    int written = Encoding.UTF8.GetBytes(src, s.Length, dest, byteCount);
                    dest[written] = 0;   // NUL 结尾
                }
            }

            return ptr;
        }

        /// <summary>释放 <see cref="AllocUtf8"/> 分配的内存。</summary>
        internal static void Free(IntPtr ptr)
        {
            if (ptr != IntPtr.Zero) Marshal.FreeHGlobal(ptr);
        }

        /// <summary>
        /// 按"两趟协议"读取一个字符串输出。
        /// </summary>
        /// <param name="read">读取委托：<c>(buffer, capacity) → 完整字节数</c>。</param>
        /// <returns>解码后的字符串；失败返回空串。</returns>
        internal static string Read(Func<IntPtr, uint, int> read)
        {
            // 第一趟：仅查长度（buffer = 0 / capacity = 0 是**合法**调用）
            int need = read(IntPtr.Zero, 0);
            if (need <= 0) return "";

            // 第二趟：按长度 + 1 取（+1 给 NUL）
            IntPtr buffer = Marshal.AllocHGlobal(need + 1);
            try
            {
                int got = read(buffer, (uint)(need + 1));
                if (got <= 0) return "";
                unsafe
                {
                    // 用实际返回的字节数解码，而不是 need：两者正常相等，
                    // 但容量不足时 got < need（截断），此时按 need 解码会读到
                    // 缓冲区外的字节。
                    return Encoding.UTF8.GetString((byte*)buffer, got);
                }
            }
            finally
            {
                Marshal.FreeHGlobal(buffer);
            }
        }

        /// <summary>
        /// 临时把一个 C# 字符串转成非托管 UTF-8，<c>using</c> 结束自动释放。
        /// </summary>
        /// <remarks>
        /// 每个跨语言调用的输入字符串都走它。看起来比"复用一个进程级缓冲区"
        /// 多了一次分配，但：① 这些调用不在每帧热路径（输入动作查询在
        /// <c>OnUpdate</c> 里，但每个动作名查询一次分配相比跨语言调用本身的开销
        /// 可忽略）；② 复用缓冲区在嵌套调用（A 的委托里再调 B）时会互相覆盖，
        /// 那是"偶发读到别人的字符串"这类最难查的 bug。正确性优先。
        /// </remarks>
        internal readonly struct Utf8Scope : IDisposable
        {
            internal IntPtr Pointer { get; }

            internal Utf8Scope(string? value)
            {
                Pointer = AllocUtf8(value);
            }

            public void Dispose() => Free(Pointer);
        }
    }
}
