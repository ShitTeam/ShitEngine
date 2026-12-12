using System;
using System.Diagnostics.CodeAnalysis;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 脚本钩子的统一派发与异常隔离 —— 引擎侧调用托管回调的<b>唯一</b>入口。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么需要这一层</b>：托管异常穿越 P/Invoke 边界等于进程崩溃
    /// （<c>ARCHITECTURE_ROADMAP.md</c> 附录「异常穿透」条）。而脚本是最容易抛异常
    /// 的代码——空引用、越界、第三方库。没有这层，任何一个脚本 bug 都会带走整个编辑器。
    /// Unity 早期正是这么崩的，后来才有了「脚本异常只打日志」。
    /// </para>
    /// <para>
    /// <b>连续失败熔断</b>：同一个脚本连续抛错
    /// <see cref="MaxConsecutiveFailures"/> 次后会被禁用（<see cref="ScriptBehaviour.IsDisabledByHost"/>）。
    /// 没有熔断的话，一个在 <see cref="ScriptBehaviour.OnUpdate"/> 里必崩的脚本
    /// 会在 144 FPS 下每秒写 144 条完整堆栈到日志文件——磁盘几小时就满，
    /// 而且真正的第一条错误被淹没。
    /// </para>
    /// <para>
    /// <b>只捕获 <see cref="Exception"/></b>，不捕获 <see cref="StackOverflowException"/> /
    /// <see cref="OutOfMemoryException"/> 这类无法安全继续的异常（前者根本不可捕获）。
    /// 那两种情况下进程已经不可信，让它挂掉比带着损坏状态继续跑更安全。
    /// </para>
    /// </remarks>
    public static class ScriptDispatcher
    {
        /// <summary>连续失败多少次后禁用该脚本。</summary>
        /// <remarks>
        /// 3 是权衡值：偶发错误（跨场景切换瞬间的空引用）不会触发熔断，
        /// 而每帧必崩的脚本会在 3 帧内被拦下。
        /// </remarks>
        public const int MaxConsecutiveFailures = 3;

        /// <summary>
        /// 安全执行一个脚本钩子。
        /// </summary>
        /// <param name="script">目标脚本。</param>
        /// <param name="hookName">钩子名（用于日志，传 <c>nameof(ScriptBehaviour.OnUpdate)</c>）。</param>
        /// <param name="action">要执行的钩子体。</param>
        /// <returns>执行成功返回 <see langword="true"/>；抛异常（已被捕获）或被禁用返回 <see langword="false"/>。</returns>
        /// <exception cref="ArgumentNullException"><paramref name="action"/> 为 <see langword="null"/>。</exception>
        [SuppressMessage(
            "Design",
            "CA1031:Do not catch general exception types",
            Justification = "捕获全部异常是**唯一正确的**实现：托管异常穿越 P/Invoke 边界等于进程崩溃。" +
                            "这里刻意不区分异常类型，改用『记日志 + 熔断』处理（见类文档与 ARCHITECTURE_ROADMAP.md 附录）。")]
        public static bool Invoke(ScriptBehaviour script, string hookName, Action action)
        {
            ArgumentNullException.ThrowIfNull(action);
            if (script is null || script.IsDisabledByHost) return false;

            try
            {
                action();
                script.ConsecutiveFailures = 0;
                return true;
            }
            catch (Exception ex)
            {
                OnHookFailed(script, hookName, ex);
                return false;
            }
        }

        /// <summary>
        /// 安全执行一个带参数的脚本钩子。
        /// </summary>
        /// <typeparam name="T">参数类型。</typeparam>
        /// <param name="script">目标脚本。</param>
        /// <param name="hookName">钩子名（日志用）。</param>
        /// <param name="argument">传给钩子的参数。</param>
        /// <param name="action">要执行的钩子体。</param>
        /// <returns>同 <see cref="Invoke"/>。</returns>
        /// <exception cref="ArgumentNullException"><paramref name="action"/> 为 <see langword="null"/>。</exception>
        [SuppressMessage(
            "Design",
            "CA1031:Do not catch general exception types",
            Justification = "同 Invoke(Action)：捕获全部异常是刻意的，见类文档。")]
        public static bool Invoke<T>(ScriptBehaviour script, string hookName, T argument, Action<T> action)
        {
            ArgumentNullException.ThrowIfNull(action);
            if (script is null || script.IsDisabledByHost) return false;

            try
            {
                action(argument);
                script.ConsecutiveFailures = 0;
                return true;
            }
            catch (Exception ex)
            {
                OnHookFailed(script, hookName, ex);
                return false;
            }
        }

        /// <summary>当前是否还能记录托管日志（宿主已挂载）。</summary>
        internal static bool CanLog => ScriptHost.IsAttached;

        private static void OnHookFailed(ScriptBehaviour script, string hookName, Exception ex)
        {
            script.ConsecutiveFailures++;

            string scriptName = script.GetType().FullName ?? script.GetType().Name;
            string owner = script.IsValid ? script.Owner.Name : "<invalid>";
            bool tripped = !script.IsDisabledByHost && script.ConsecutiveFailures >= MaxConsecutiveFailures;
            if (tripped) script.IsDisabledByHost = true;

            // 宿主未挂载时（单元测试/初始化失败）只能退到 Trace/Console；
            // 用 IsAttached 而不是 try/catch：日志本身不该再抛异常。
            string message =
                $"脚本 {scriptName}（对象 {owner}）在 {hookName} 中抛出异常" +
                (tripped ? $"——连续失败 {script.ConsecutiveFailures} 次，本脚本已被禁用。" : "。") +
                Environment.NewLine + ex;

            if (CanLog)
            {
                ScriptHost.Log.Log(ScriptLogLevel.Error, message);
            }
            else
            {
                System.Diagnostics.Trace.WriteLine(message);
            }
        }

        /// <summary>
        /// 重置一个脚本的失败计数与禁用标志（编辑器重新进入运行态时调用）。
        /// </summary>
        /// <remarks>
        /// 与 C++ <c>BehaviorSystem::resetAllBehaviors()</c> 配套：那边重置
        /// <c>isStarted</c> 让 <c>onStart</c> 重新跑，这边重置熔断状态让
        /// 「上次运行时被禁用的脚本」重新有机会执行——否则改完 bug 点播放仍然不生效，
        /// 用户会以为是引擎坏了。
        /// </remarks>
        public static void Reset(ScriptBehaviour script)
        {
            if (script is null) return;
            script.ConsecutiveFailures = 0;
            script.IsDisabledByHost = false;
        }
    }
}
