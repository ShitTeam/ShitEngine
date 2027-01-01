using System;
using System.Collections.Generic;
using ShitEngine.Runtime;

namespace ShitEngine
{
    /// <summary>
    /// 场景查询门面 —— 对应 C++ <c>Shit::Scene</c> 的只读部分。
    /// </summary>
    /// <remarks>
    /// <para>
    /// C++ 侧的 <c>Scene</c> 是对象的<b>所有者</b>（<c>std::vector&lt;std::unique_ptr&lt;GameObject&gt;&gt;</c>）；
    /// 托管侧<b>不复制所有权</b>，只提供查询与创建入口。所有权、销毁、延迟队列
    /// 全部留在 C++ 侧——这正是「代理而非影子对象模型」的核心
    /// （<c>ARCHITECTURE_ROADMAP.md</c> §4 决策 1）。
    /// </para>
    /// <para>
    /// 新建对象必须走这里，因为 C++ <c>GameObject</c> 的构造函数是 private，
    /// 只能由 <c>Scene</c> 创建。托管侧照抄这条约束，不给
    /// <c>new GameObject()</c> 的存在空间。
    /// </para>
    /// </remarks>
    public static class Scene
    {
        /// <summary>当前场景名。</summary>
        public static string Name => ScriptHost.World.CurrentSceneName;

        /// <summary>场景结构代数（任何对象/组件增删、改名、改父都会递增）。</summary>
        /// <remarks>
        /// 编辑器据此判断「场景内容是否变化」并重建场景树。脚本侧可用于
        /// 「只在结构变化时重扫一遍」这类优化，对应 C++ <c>Scene::getGeneration()</c>。
        /// </remarks>
        public static ulong Generation => ScriptHost.World.CurrentSceneGeneration;

        /// <summary>遍历当前场景的全部对象（快照，遍历期间增删对象安全）。</summary>
        /// <remarks>
        /// <b>返回快照而不是活视图</b>：C++ 侧「迭代场景容器时直接删除元素」崩过多次
        /// （见 <c>AGENTS.md</c>），托管侧从 API 形状上就杜绝这种写法。
        /// </remarks>
        public static IReadOnlyList<GameObject> GameObjects => ScriptHost.World.GetGameObjects();

        /// <summary>按名查找对象；找不到返回 <see cref="GameObject.None"/>。</summary>
        /// <param name="name">对象名（精确匹配，区分大小写）。</param>
        public static GameObject Find(string name)
        {
            ulong handle = ScriptHost.World.FindGameObject(name ?? "");
            return handle == 0 ? GameObject.None : new GameObject(handle);
        }

        /// <summary>创建对象并返回句柄。</summary>
        /// <param name="name">对象名。</param>
        /// <remarks>
        /// 创建即属于场景：立即进入容器并触发组件挂载回调，同帧的
        /// <see cref="GameObjects"/> 与 <see cref="Find"/> 都能看到它；只有销毁是
        /// 延迟到帧末的。与 C++ 侧行为一致。
        /// </remarks>
        public static GameObject CreateGameObject(string name) =>
            new GameObject(ScriptHost.World.CreateGameObject(name ?? ""));

        /// <summary>按类型名创建组件并挂到对象上；失败返回 <see langword="null"/>。</summary>
        /// <param name="gameObject">目标对象。</param>
        /// <param name="typeName">组件类型名（裸名或 C# 全名）。</param>
        /// <remarks>
        /// 非泛型版本，供数据驱动的场合（「按配置里的类型名字符串挂组件」）使用。
        /// 泛型版本见 <see cref="GameObject.AddComponent{T}"/>。
        /// <para>
        /// <b>每类型一组件（硬约束）</b>：对象已持有该类型时返回已有实例的句柄，不新建。
        /// </para>
        /// </remarks>
        public static Component? AddComponent(GameObject gameObject, string typeName)
        {
            if (gameObject is null || !gameObject.IsValid) return null;
            ulong uuid = ScriptHost.World.AddComponent(gameObject.Handle, typeName ?? "");
            return uuid == 0 ? null : new Component(uuid);
        }

        /// <summary>加载 .scene 文件并替换当前场景；成功返回 true。</summary>
        public static bool LoadScene(string scenePath)
        {
            if (string.IsNullOrEmpty(scenePath)) return false;
            return ScriptHost.World.LoadScene(scenePath);
        }

        /// <summary>实例化 .prefab 资产到当前场景；失败返回 <see cref="GameObject.None"/>。</summary>
        public static GameObject InstantiatePrefab(string prefabPath, string name = "")
        {
            if (string.IsNullOrEmpty(prefabPath)) return GameObject.None;
            ulong handle = ScriptHost.World.InstantiatePrefab(prefabPath, name ?? "");
            return handle == 0 ? GameObject.None : new GameObject(handle);
        }
    }
}
