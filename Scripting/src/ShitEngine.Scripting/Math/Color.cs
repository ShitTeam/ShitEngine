using System;
using System.Globalization;

namespace ShitEngine
{
    /// <summary>
    /// RGBA 颜色（每通道 8 位），对应 C++ 侧的 <c>Shit::Color</c>。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>布局必须与 C++ 逐字节一致</b>：C++ 的 <c>Color</c> 是 4 个连续 <c>std::uint8_t</c>，
    /// 共 4 字节，字段顺序为 <c>red, green, blue, alpha</c>。
    /// 注意它<b>不是</b> <c>glm::vec4</c>（那是 16 字节浮点）——早期 C++ 代码曾按 16 字节读写
    /// 这个 4 字节结构，越界踩内存；托管侧同理：一旦这里改成 <c>float</c> 通道，
    /// 跨 ABI 传参会把相邻内存读成颜色分量。
    /// </para>
    /// <para>
    /// 与 C++ 命名对照：C++ 用 <c>red/green/blue/alpha</c>（不缩写），
    /// 托管侧按 C# 惯例用 <c>Red/Green/Blue/Alpha</c>，语义与顺序完全一致。
    /// </para>
    /// </remarks>
    public readonly struct Color : IEquatable<Color>
    {
        /// <summary>红色通道。</summary>
        public byte Red { get; }

        /// <summary>绿色通道。</summary>
        public byte Green { get; }

        /// <summary>蓝色通道。</summary>
        public byte Blue { get; }

        /// <summary>Alpha（不透明度）。</summary>
        public byte Alpha { get; }

        /// <summary>用四个分量构造。</summary>
        public Color(byte red, byte green, byte blue, byte alpha = 255)
        {
            Red = red;
            Green = green;
            Blue = blue;
            Alpha = alpha;
        }

        /// <summary>不透明黑 (0, 0, 0, 255)。</summary>
        public static Color Black => new Color(0, 0, 0, 255);

        /// <summary>不透明白 (255, 255, 255, 255)——与 C++ <c>Color</c> 的默认值一致。</summary>
        public static Color White => new Color(255, 255, 255, 255);

        /// <summary>完全透明 (0, 0, 0, 0)。</summary>
        public static Color Transparent => new Color(0, 0, 0, 0);

        /// <summary>返回替换了 Alpha 的副本（常用于「同色不同透明度」）。</summary>
        public Color WithAlpha(byte alpha) => new Color(Red, Green, Blue, alpha);

        /// <summary>0..1 浮点分量插值（用于颜色过渡；结果四舍五入到 8 位）。</summary>
        public static Color Lerp(Color a, Color b, float t)
        {
            float clamped = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            return new Color(
                (byte)MathF.Round(a.Red + ((b.Red - a.Red) * clamped)),
                (byte)MathF.Round(a.Green + ((b.Green - a.Green) * clamped)),
                (byte)MathF.Round(a.Blue + ((b.Blue - a.Blue) * clamped)),
                (byte)MathF.Round(a.Alpha + ((b.Alpha - a.Alpha) * clamped)));
        }

        /// <summary>值相等。</summary>
        public static bool operator ==(Color a, Color b) =>
            a.Red == b.Red && a.Green == b.Green && a.Blue == b.Blue && a.Alpha == b.Alpha;

        /// <summary>值不等。</summary>
        public static bool operator !=(Color a, Color b) => !(a == b);

        /// <inheritdoc />
        public bool Equals(Color other) => this == other;

        /// <inheritdoc />
        public override bool Equals(object? obj) => obj is Color other && Equals(other);

        /// <inheritdoc />
        public override int GetHashCode() => HashCode.Combine(Red, Green, Blue, Alpha);

        /// <summary>调试输出，形如 <c>RGBA(255, 128, 0, 255)</c>。</summary>
        public override string ToString() =>
            string.Format(CultureInfo.InvariantCulture, "RGBA({0}, {1}, {2}, {3})", Red, Green, Blue, Alpha);
    }
}
