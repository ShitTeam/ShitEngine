namespace ShitEngine.Reflection
{
    /// <summary>
    /// 资产类型 —— C++ <c>Shit::AssetType</c> 的托管镜像。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>数值必须与 C++ 侧逐项相等</b>（<c>Engine/include/ShitEngine/Reflection/FieldKind.h</c>）。
    /// </para>
    /// <para>
    /// 用途：让「这个字符串字段是一个资产路径」从<b>命名猜测</b>变成<b>显式声明</b>。
    /// 此前 C++ 检查器靠字段名里有没有 texture/audio/font 关键字来猜，字段一改名
    /// （<c>m_faceImage</c>）控件就从「拖拽 + 浏览」退化成纯文本框；而且猜出来的语义
    /// <b>引擎侧看不见</b>，导出时不知道某个字符串其实指向包外资产。
    /// C# 侧同理：<c>[Export(AssetType = AssetType.Texture)] public string FaceImage;</c>
    /// 之后，检查器渲染拖拽控件、导出收集依赖都不再依赖你的字段命名。
    /// </para>
    /// </remarks>
    public enum AssetType : byte
    {
        /// <summary>不是资产引用（普通字符串）。</summary>
        None = 0,

        /// <summary>资产路径，类型不限。</summary>
        Any = 1,

        /// <summary>图片（png/jpg/bmp/webp/gif）。</summary>
        Texture = 2,

        /// <summary>音频（wav/ogg/mp3/flac）。</summary>
        Audio = 3,

        /// <summary>字体（ttf/otf/ttc）。</summary>
        Font = 4,

        /// <summary>动画剪辑（.anim）。</summary>
        Animation = 5,

        /// <summary>场景（.scene）。</summary>
        Scene = 6,

        /// <summary>预置体（.prefab）。</summary>
        Prefab = 7,
    }
}
