using System;
using System.Collections.Generic;

using ShitEngine;
using ShitEngine.Reflection;

namespace SampleGame
{
    /// <summary>
    /// 示例脚本 —— 覆盖每个 <c>[Export]</c> 字段类型，用于端到端验证。
    /// </summary>
    /// <remarks>
    /// <para>
    /// 这个类的**字段集合本身就是测试用例**：每一个成员代表一种
    /// <see cref="FieldKind"/>，而托管 ↔ 引擎的 JSON 形状必须逐种对齐。
    /// 少一种就少一条验证覆盖 —— 而形状不一致的症状是静默丢数据，
    /// 不会崩溃、不会报错。
    /// </para>
    /// <para>
    /// 它与 `Scripting/src/ShitEngine.Scripting/ScriptBehaviour.cs` 的
    /// XML 示例保持一致（那个示例是给用户看的，这个是给测试用的）。
    /// </para>
    /// </remarks>
    [ScriptComponent(DisplayName = "示例玩家", Category = "测试")]
    public sealed class SamplePlayer : ScriptBehaviour
    {
        /// <summary>浮点字段（<c>FieldKind.Float</c>）。</summary>
        [Export(DisplayName = "移动速度", Min = 0f, Max = 1000f, Step = 10f, Unit = "px/s")]
        public float Speed { get; set; } = 200.0f;

        /// <summary>整数字段（<c>FieldKind.Int32</c>）。</summary>
        [Export(DisplayName = "生命值")]
        public int Health { get; set; } = 100;

        /// <summary>布尔字段（<c>FieldKind.Bool</c>）。</summary>
        [Export(DisplayName = "无敌")]
        public bool Invincible { get; set; }

        /// <summary>字符串字段（<c>FieldKind.String</c>）。</summary>
        [Export(DisplayName = "称号")]
        public string Title { get; set; } = "勇者";

        /// <summary>资产引用字段（<c>FieldKind.AssetRef</c>，载荷仍是路径）。</summary>
        [Export(DisplayName = "头像", AssetType = AssetType.Texture)]
        public string AvatarPath { get; set; } = "";

        /// <summary>向量字段（<c>FieldKind.Vector2</c>，JSON 是 <c>[x, y]</c> 数组）。</summary>
        [Export(DisplayName = "出生点")]
        public Vector2 SpawnPoint { get; set; } = new Vector2(10.0f, 20.0f);

        /// <summary>枚举字段（<c>FieldKind.Enum</c>，JSON 是整数）。</summary>
        [Export(DisplayName = "阵营")]
        public Faction Team { get; set; } = Faction.Player;

        /// <summary>容器字段（<c>FieldKind.Container</c>，JSON 是数组）。</summary>
        [Export(DisplayName = "道具列表")]
        public List<string> Items { get; set; } = new List<string>();

        /// <summary>只读但仍落盘的字段（<c>serializeAlways</c> 语义）。</summary>
        [Export(DisplayName = "运行时长", ReadOnly = true, SerializeAlways = true)]
        public float Elapsed { get; set; }

        // ── 非导出成员：必须**不**出现在描述符里 ──

        /// <summary>
        /// 普通属性（无 <c>[Export]</c>）——不该进反射表。
        /// </summary>
        /// <remarks>
        /// 写成属性而不是 public 字段：CA1051 禁止可见实例字段，而它是对的 ——
        /// 这也正是 <c>[Export]</c> 支持属性的理由（<see cref="ExportAttribute"/>
        /// 的文档里写过：只支持字段会逼用户写 public 可变字段）。
        /// </remarks>
        public float NotExported { get; set; }

        /// <summary>私有状态 —— 不该进反射表。</summary>
        private int _privateCounter;

        /// <summary>钩子调用计数（验证派发确实发生了）。</summary>
        public int UpdateCount { get; private set; }

        /// <inheritdoc />
        public override void OnStart()
        {
            // 用一个可观测的副作用证明 OnStart 真的跑了
            Title = "已开始";
        }

        /// <inheritdoc />
        public override void OnUpdate()
        {
            ++UpdateCount;
            ++_privateCounter;
            Elapsed += Time.DeltaTime;
        }

        /// <inheritdoc />
        public override void OnFixedUpdate(float fixedDeltaTime)
        {
            // 固定步里累加：验证 fixedDt 参数真的传进来了
            Elapsed += fixedDeltaTime;
        }
    }

    /// <summary>示例枚举 —— 验证 <c>FieldKind.Enum</c> 的数值契约。</summary>
    public enum Faction
    {
        /// <summary>中立。</summary>
        Neutral = 0,

        /// <summary>玩家方。</summary>
        Player = 1,

        /// <summary>敌对方。</summary>
        Enemy = 2,
    }

    /// <summary>
    /// 第二个示例脚本 —— 验证"同一对象上能挂两个不同脚本类型"。
    /// </summary>
    /// <remarks>
    /// 这条正是 Phase 3.2 里 <c>ManagedComponent::getTypeInfo()</c> 存在的理由：
    /// 若类型身份退回 <c>typeid(*comp)</c>，两个脚本会拿到同一个 typeId，
    /// 后者把前者**静默覆盖**（组件容器是 map，同键覆盖）。
    /// </remarks>
    [ScriptComponent(DisplayName = "示例旋转器")]
    public sealed class SampleSpinner : ScriptBehaviour
    {
        /// <summary>每秒旋转角度。</summary>
        [Export(DisplayName = "角速度", Unit = "deg/s")]
        public float DegreesPerSecond { get; set; } = 90.0f;

        /// <inheritdoc />
        public override void OnUpdate()
        {
            Rotation += DegreesPerSecond * Time.DeltaTime;
        }
    }
}
