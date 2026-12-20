using System;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 一个引擎世界的全部后端句柄集合。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么把四个后端打成一个对象而不是四个静态属性。</b>引擎是全同步单线程的，
    /// 但编辑器进程里同时存在多个 <c>EngineContext</c>（预览上下文 + 编辑上下文）。
    /// C++ 侧解决这个问题的办法是 <c>EngineContext::setCurrent()</c> 切换静态门面的目标；
    /// 托管侧照抄同一形状：一次 <see cref="ScriptHost.Attach"/> 换掉整组后端，
    /// 不存在「世界换了、时间源还是旧的」这种半切换状态。
    /// </para>
    /// <para>
    /// 这个类是 <see langword="sealed"/> + 不可变的：世界切换必须是原子的，
    /// 允许中途改 <see cref="World"/> 就等于允许不一致。
    /// </para>
    /// </remarks>
    public sealed class ScriptWorld
    {
        /// <summary>世界名（场景名或项目名，仅用于日志与诊断）。</summary>
        public string Name { get; }

        /// <summary>对象/组件/变换访问后端。</summary>
        public IWorldBackend World { get; }

        /// <summary>时间源。</summary>
        public ITimeSource Time { get; }

        /// <summary>输入源。</summary>
        public IInputSource Input { get; }

        /// <summary>日志出口。</summary>
        public ILogSink Log { get; }

        /// <summary>构造一个世界。</summary>
        /// <exception cref="ArgumentNullException">任一后端为 <see langword="null"/>。</exception>
        public ScriptWorld(string name, IWorldBackend world, ITimeSource time, IInputSource input, ILogSink log)
        {
            Name = name ?? "";
            World = world ?? throw new ArgumentNullException(nameof(world));
            Time = time ?? throw new ArgumentNullException(nameof(time));
            Input = input ?? throw new ArgumentNullException(nameof(input));
            Log = log ?? throw new ArgumentNullException(nameof(log));
        }

        /// <summary>调试输出。</summary>
        public override string ToString() => string.IsNullOrEmpty(Name) ? "ScriptWorld" : $"ScriptWorld({Name})";
    }

    /// <summary>
    /// 托管侧当前世界的静态门面 —— 对应 C++ <c>Shit::EngineContext::current()</c>。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <see cref="ShitEngine.Time"/> / <see cref="ShitEngine.Input"/> / <see cref="ShitEngine.Debug"/>
    /// 三个静态类全部经这里取后端，因此宿主只需一次 <see cref="Attach"/> 就绪。
    /// </para>
    /// <para>
    /// <b>未挂载时访问一律抛异常，不静默降级。</b>这是刻意的：
    /// 静默返回零值的门面会让「脚本没生效」表现为「游戏看着正常但什么都不动」，
    /// 那是本项目明确拒绝的失败模式（检查器里「看起来能改、输入被静默丢弃」同理）。
    /// 异常消息会直接指出该调什么。
    /// </para>
    /// </remarks>
    public static class ScriptHost
    {
        private static ScriptWorld? s_current;

        /// <summary>当前世界；未挂载时为 <see langword="null"/>。</summary>
        public static ScriptWorld? CurrentOrNull => s_current;

        /// <summary>当前世界。未挂载时抛 <see cref="InvalidOperationException"/>。</summary>
        /// <exception cref="InvalidOperationException">尚未调用 <see cref="Attach"/>。</exception>
        public static ScriptWorld Current =>
            s_current ?? throw new InvalidOperationException(
                "ShitEngine 托管运行时尚未挂载：宿主进程必须先调用 ScriptHost.Attach(world)。" +
                "（若你在单元测试里，请先构造一个测试用的 ScriptWorld。）");

        /// <summary>是否已挂载。</summary>
        public static bool IsAttached => s_current is not null;

        /// <summary>
        /// 挂载世界（宿主初始化时调用一次）。
        /// </summary>
        /// <remarks>
        /// 重复挂载会替换旧世界并打一条警告——这覆盖「编辑器切换预览上下文」的场景，
        /// 但重复挂载通常意味着宿主逻辑有问题，所以不静默。
        /// </remarks>
        /// <exception cref="ArgumentNullException"><paramref name="world"/> 为 <see langword="null"/>。</exception>
        public static void Attach(ScriptWorld world)
        {
            ArgumentNullException.ThrowIfNull(world);
            if (s_current is not null)
            {
                // 用旧世界的日志出口记警告：新世界还没装上，此时它是唯一可用的 sink。
                s_current.Log.Log(
                    ScriptLogLevel.Warning,
                    $"ScriptHost 被重复挂载（旧 = {s_current}，新 = {world}）——编辑器切换上下文时属正常，其余情况请检查宿主逻辑。");
            }

            s_current = world;
        }

        /// <summary>
        /// 卸载当前世界（宿主关闭 / 编辑器切走时调用）。
        /// </summary>
        /// <remarks>
        /// 卸载后 <see cref="Current"/> 会重新抛异常。这是有意的硬边界：
        /// 卸载后再让脚本跑，等于让代码在「引擎已销毁」的状态下访问句柄，
        /// 而引擎侧的句柄此时可能已失效——宁可红，不要静默读到垃圾。
        /// </remarks>
        public static void Detach()
        {
            s_current = null;
        }

        /// <summary>内部：取日志出口（供 <see cref="Debug"/> 使用；未挂载时抛异常）。</summary>
        internal static ILogSink Log => Current.Log;

        /// <summary>内部：取时间源。</summary>
        internal static ITimeSource Time => Current.Time;

        /// <summary>内部：取输入源。</summary>
        internal static IInputSource Input => Current.Input;

        /// <summary>内部：取世界访问后端。</summary>
        internal static IWorldBackend World => Current.World;
    }
}
