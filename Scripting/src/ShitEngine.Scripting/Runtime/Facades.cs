using System;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 时间查询 —— 对应 C++ <c>Shit::Time</c> 的静态门面。
    /// </summary>
    /// <remarks>
    /// <para>
    /// C# 不能像 C++ 那样给成员和类型取同名（<c>Time.DeltaTime</c> 里的 <c>Time</c>
    /// 已经是类型），因此这里用 <see cref="DeltaTime"/> 属性而非 C++ 的
    /// <c>Time::GetDeltaTime()</c>。语义逐条对齐，见 <see cref="ITimeSource"/>。
    /// </para>
    /// <para>
    /// <b>不要在 <c>OnFixedUpdate</c> 里用 <see cref="DeltaTime"/></b>：那是渲染帧耗时，
    /// 而固定步阶段的正确步长是回调参数 <c>fixedDeltaTime</c>。
    /// 两者混用会让物理施力随帧率漂移——这是 Unity 教程里最常见的错误之一。
    /// </para>
    /// </remarks>
    public static class Time
    {
        /// <summary>上一帧耗时（秒）。仅适用于 <c>OnUpdate</c>。</summary>
        public static float DeltaTime => ScriptHost.Time.DeltaTime;

        /// <summary>引擎启动至今的总时长（秒）。</summary>
        public static double TotalTime => ScriptHost.Time.TotalTime;

        /// <summary>目标帧率上限（0 = 不限）。</summary>
        public static int TargetFps => ScriptHost.Time.TargetFps;

        /// <summary>设帧率上限（0 = 不限）。</summary>
        public static void SetTargetFps(int fps) => ScriptHost.Time.SetTargetFps(fps);
    }

    /// <summary>
    /// 输入查询 —— 对应 C++ <c>Shit::Input</c> 的静态门面。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>三态语义与 C++ 完全一致，与 Unity 相反</b>：
    /// <list type="table">
    /// <item><term><c>Down</c></term><description>刚按下（仅一帧）</description></item>
    /// <item><term><c>Pressed</c></term><description>持续按住</description></item>
    /// <item><term><c>Released</c></term><description>刚松开（仅一帧）</description></item>
    /// </list>
    /// Unity 的 <c>GetKeyDown</c> 等于这里的 <c>IsKeyDown</c>，但 Unity 的 <c>GetKey</c>
    /// 等于这里的 <c>IsKeyPressed</c>。**故意不跟 Unity 走**：脚本作者在 C++ 与 C#
    /// 之间来回切，用词一致比迁就 Unity 更重要；两套语义并存才是真正的踩坑源。
    /// </para>
    /// <para>
    /// <b>优先用动作映射</b>（<see cref="IsActionDown"/>）：键位到动作的绑定在
    /// 项目设置里配置，玩家可改键，脚本不用动。
    /// </para>
    /// </remarks>
    public static class Input
    {
        /// <summary>键是否刚按下（仅一帧）。</summary>
        public static bool IsKeyDown(KeyCode key) => ScriptHost.Input.IsKeyDown(key);

        /// <summary>键是否持续按住。</summary>
        public static bool IsKeyPressed(KeyCode key) => ScriptHost.Input.IsKeyPressed(key);

        /// <summary>键是否刚松开（仅一帧）。</summary>
        public static bool IsKeyReleased(KeyCode key) => ScriptHost.Input.IsKeyReleased(key);

        /// <summary>鼠标键是否刚按下。</summary>
        public static bool IsMouseButtonDown(MouseButton button) => ScriptHost.Input.IsMouseButtonDown(button);

        /// <summary>鼠标键是否持续按住。</summary>
        public static bool IsMouseButtonPressed(MouseButton button) => ScriptHost.Input.IsMouseButtonPressed(button);

        /// <summary>鼠标键是否刚松开。</summary>
        public static bool IsMouseButtonReleased(MouseButton button) => ScriptHost.Input.IsMouseButtonReleased(button);

        /// <summary>鼠标位置（逻辑坐标）。</summary>
        public static Vector2 MousePosition => ScriptHost.Input.MousePosition;

        /// <summary>本帧滚轮增量。</summary>
        public static Vector2 MouseScroll => ScriptHost.Input.MouseScroll;

        /// <summary>动作是否刚触发。</summary>
        public static bool IsActionDown(string action) => ScriptHost.Input.IsActionDown(action);

        /// <summary>动作是否持续触发。</summary>
        public static bool IsActionPressed(string action) => ScriptHost.Input.IsActionPressed(action);

        /// <summary>动作是否刚结束。</summary>
        public static bool IsActionReleased(string action) => ScriptHost.Input.IsActionReleased(action);

        /// <summary>轴值（-1 / 0 / 1）。</summary>
        public static float GetAxis(string axis) => ScriptHost.Input.GetAxis(axis);
    }

    /// <summary>
    /// 日志输出 —— 对应 C++ 的 <c>ST_TRACE</c> … <c>ST_CRITICAL</c> 六个宏。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 与 C++ 的分层一致：引擎内部日志走 Core logger（<c>ST_CORE_*</c>），
    /// 用户/脚本日志走 Client logger（<c>ST_*</c>）。托管侧只有「脚本日志」一种身份，
    /// 因此这里全部落到 Client logger —— 与 C++ 插件里的 <c>ST_INFO</c> 同一个 sink，
    /// 编辑器的日志面板因此能同时看到引擎与脚本的输出。
    /// </para>
    /// <para>
    /// <b>不要用 <c>Console.WriteLine</c>。</b> 它绕过 spdlog，日志面板看不见，
    /// 而且和引擎日志的时序对不齐（排查时序问题时非常致命）。
    /// </para>
    /// </remarks>
    public static class Debug
    {
        /// <summary>最细粒度追踪。</summary>
        public static void LogTrace(string message) => ScriptHost.Log.Log(ScriptLogLevel.Trace, message);

        /// <summary>调试信息。</summary>
        public static void LogDebug(string message) => ScriptHost.Log.Log(ScriptLogLevel.Debug, message);

        /// <summary>普通信息。</summary>
        public static void LogInfo(string message) => ScriptHost.Log.Log(ScriptLogLevel.Info, message);

        /// <summary>警告（非致命降级）。</summary>
        public static void LogWarning(string message) => ScriptHost.Log.Log(ScriptLogLevel.Warning, message);

        /// <summary>错误（功能失败但进程可继续）。</summary>
        public static void LogError(string message) => ScriptHost.Log.Log(ScriptLogLevel.Error, message);

        /// <summary>致命错误。</summary>
        public static void LogCritical(string message) => ScriptHost.Log.Log(ScriptLogLevel.Critical, message);

        /// <summary>当前进程是否已附加托管调试器。</summary>
        public static bool IsDebuggerAttached => System.Diagnostics.Debugger.IsAttached;

        /// <summary>附加了调试器时在此处断下；未附加时是 no-op。</summary>
        public static void Break()
        {
            if (System.Diagnostics.Debugger.IsAttached)
            {
                System.Diagnostics.Debugger.Break();
            }
        }

        /// <summary>
        /// 调试断言 —— 对应 C++ <c>ST_ASSERT</c>。
        /// </summary>
        /// <remarks>
        /// 语义与 C++ 侧一致：<b>只用于「此处为假则代码逻辑一定有 bug」</b>，
        /// 不用于用户输入或可恢复错误（那应该返回 false / 记 WARNING）。
        /// C++ 侧在 Release 把断言编译成 no-op 并 abort；托管侧不 abort 进程
        /// （脚本崩溃不该带走整个编辑器），改为记 CRITICAL 日志后抛
        /// <see cref="InvalidOperationException"/>——同一「开发期必须炸出来」的意图，
        /// 但炸的是脚本而不是编辑器。
        /// </remarks>
        /// <exception cref="InvalidOperationException"><paramref name="condition"/> 为假。</exception>
        public static void Assert(bool condition, string message)
        {
            if (condition) return;
            string text = "ASSERT FAILED: " + (message ?? "");
            ScriptHost.Log.Log(ScriptLogLevel.Critical, text);
            throw new InvalidOperationException(text);
        }
    }
}
