using System;

using ShitEngine;
using ShitEngine.Reflection;

namespace SampleGame
{
    /// <summary>
    /// `.scene` 往返探针 —— 验证「字段值在 <c>OnStart</c> 之前就已被恢复」。
    /// </summary>
    /// <remarks>
    /// <para>
    /// **为什么需要这个类**：`SamplePlayer.OnStart` 会把 <c>Title</c> 改写成
    /// 「已开始」，于是从外部读 <c>Title</c> 无法区分「值是从 `.scene` 恢复的」
    /// 与「值是 C# 默认值」。这个探针不做任何写入，只在 <c>OnStart</c> 里
    /// 把观察到的值**记下来**，让外部可以判定恢复时序是否正确。
    /// </para>
    /// <para>
    /// 它盯的是一个真实缺陷（本次修复）：`Prefab::applyInternal` 的顺序是
    /// 「建组件 → 写字段 → 挂载」，而托管实例在挂载后才创建。若写访问器在
    /// 实例缺失时直接返回失败，字段值会被静默丢弃 —— 症状是「保存场景时
    /// 值是对的，重开就变回默认值」，且没有任何错误提示。
    /// </para>
    /// <para>
    /// <c>ObservedAtStart</c> 必须带 <see cref="ExportAttribute.SerializeAlways"/>
    /// 才能被外部读到（只读字段默认不落盘也不出现在描述符里）；
    /// 但它**不落盘**这一点也很重要：探针自己不能被序列化进去，
    /// 否则下一次加载读到的就是上一次的观察结果，测试自证。
    /// </para>
    /// </remarks>
    [ScriptComponent(DisplayName = "场景往返探针", Category = "测试")]
    public sealed class SceneRoundTripProbe : ScriptBehaviour
    {
        /// <summary>被观察的整数字段（`.scene` 里写入 4242 用于判定）。</summary>
        [Export(DisplayName = "观察值")]
        public int Observed { get; set; }

        /// <summary>被观察的字符串字段（`.scene` 里写入「来自场景」）。</summary>
        [Export(DisplayName = "观察文本")]
        public string ObservedText { get; set; } = "默认文本";

        /// <summary>
        /// `OnStart` 那一刻看到的 <see cref="Observed"/>。
        /// </summary>
        /// <remarks>
        /// 可读但**不落盘**（<c>ReadOnly</c> 且不带 <c>SerializeAlways</c>）：
        /// 外部经反射能读到它，而写回场景时会被跳过 —— 这正是探针需要的行为。
        /// </remarks>
        [Export(DisplayName = "启动时观察值", ReadOnly = true)]
        public int ObservedAtStart { get; set; } = -1;

        /// <summary>
        /// `OnStart` 那一刻看到的 <see cref="ObservedText"/>。
        /// </summary>
        [Export(DisplayName = "启动时观察文本", ReadOnly = true)]
        public string ObservedTextAtStart { get; set; } = "<未运行>";

        /// <inheritdoc />
        public override void OnStart()
        {
            // 只记录，不修改被观察字段 —— 否则就无法判断恢复是否发生过。
            ObservedAtStart = Observed;
            ObservedTextAtStart = ObservedText;

            // 打到引擎日志里：这是**唯一**能从进程外部看到探针结论的通道。
            // 没有这一行的话，`.scene` 字段恢复是否发生只能靠"再存一次场景
            // 然后比对 JSON"，而那条路要先过一遍检查器回读，噪声更大。
            Debug.LogInfo($"[往返探针] OnStart 观察到 Observed={Observed} " +
                          $"ObservedText=\"{ObservedText}\" " +
                          $"（期望 4242 / \"来自场景\"）");
        }
    }
}
