using System;
using System.Globalization;

namespace ShitEngine
{
    /// <summary>
    /// 二维向量（<c>float</c> 精度），对应 C++ 侧的 <c>Shit::Vector2</c>（即 <c>glm::vec2</c>）。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>布局必须与 C++ 逐字节一致</b>：<c>glm::vec2</c> 是两个连续 <c>float</c>，因此这里也是
    /// 两个 <c>float</c> 字段（展开为两个 <c>float</c> 自动属性对应同布局），共 8 字节。
    /// 这是将来 C ABI 按值传参的前提——布局一错，托管/原生边界静默读出垃圾值，
    /// 与 <c>AGENTS.md</c> 里「反射头改了忘重扫」是同一类事故。
    /// 单元测试用 <c>Marshal.SizeOf</c> 钉住这一点。
    /// </para>
    /// <para>
    /// <c>readonly struct</c> 而非可变结构体：C++ 侧 <c>Vector2</c> 确实可变（<c>v.x = 1</c>），
    /// 但托管侧让结构体不可变能消除「改副本不生效」这类最难查的 bug——脚本里写
    /// <c>transform.Position.X = 1</c> 会直接编译失败，而不是静默无效（Unity 踩过这个坑）。
    /// 需要修改时用 <c>WithX</c> / <c>WithY</c> 或整体赋值。
    /// </para>
    /// </remarks>
    public readonly struct Vector2 : IEquatable<Vector2>
    {
        /// <summary>X 分量。</summary>
        public float X { get; }

        /// <summary>Y 分量。</summary>
        public float Y { get; }

        /// <summary>构造向量。</summary>
        public Vector2(float x, float y)
        {
            X = x;
            Y = y;
        }

        /// <summary>(0, 0)</summary>
        public static Vector2 Zero => default;

        /// <summary>(1, 1)</summary>
        public static Vector2 One => new Vector2(1.0f, 1.0f);

        /// <summary>(1, 0)</summary>
        public static Vector2 UnitX => new Vector2(1.0f, 0.0f);

        /// <summary>(0, 1)</summary>
        public static Vector2 UnitY => new Vector2(0.0f, 1.0f);

        /// <summary>返回替换了 X 分量的副本（不可变结构体的「逐分量修改」写法）。</summary>
        public Vector2 WithX(float x) => new Vector2(x, Y);

        /// <summary>返回替换了 Y 分量的副本。</summary>
        public Vector2 WithY(float y) => new Vector2(X, y);

        /// <summary>模长。</summary>
        public float Length => MathF.Sqrt((X * X) + (Y * Y));

        /// <summary>模长平方（比较长度时避免开方）。</summary>
        public float SqrLength => (X * X) + (Y * Y);

        /// <summary>单位化；零向量返回零向量（不产生 NaN）。</summary>
        public Vector2 Normalized
        {
            get
            {
                float length = Length;
                return length > 1e-6f ? new Vector2(X / length, Y / length) : Zero;
            }
        }

        /// <summary>点积。</summary>
        public static float Dot(Vector2 a, Vector2 b) => (a.X * b.X) + (a.Y * b.Y);

        /// <summary>线性插值（<paramref name="t"/> 不做钳制，与 <c>glm::mix</c> 一致）。</summary>
        public static Vector2 Lerp(Vector2 a, Vector2 b, float t) => new Vector2(a.X + ((b.X - a.X) * t), a.Y + ((b.Y - a.Y) * t));

        /// <summary>分量相加。</summary>
        public static Vector2 operator +(Vector2 a, Vector2 b) => new Vector2(a.X + b.X, a.Y + b.Y);

        /// <summary>分量相减。</summary>
        public static Vector2 operator -(Vector2 a, Vector2 b) => new Vector2(a.X - b.X, a.Y - b.Y);

        /// <summary>取负。</summary>
        public static Vector2 operator -(Vector2 a) => new Vector2(-a.X, -a.Y);

        /// <summary>逐分量缩放。</summary>
        public static Vector2 operator *(Vector2 a, Vector2 b) => new Vector2(a.X * b.X, a.Y * b.Y);

        /// <summary>整体缩放。</summary>
        public static Vector2 operator *(Vector2 a, float scalar) => new Vector2(a.X * scalar, a.Y * scalar);

        /// <summary>整体缩放（标量在左）。</summary>
        public static Vector2 operator *(float scalar, Vector2 a) => a * scalar;

        /// <summary>逐分量相除。</summary>
        public static Vector2 operator /(Vector2 a, float scalar) => new Vector2(a.X / scalar, a.Y / scalar);

        /// <summary>值相等（逐分量精确比较；与 C++ 的 <c>operator==</c> 同义）。</summary>
        public static bool operator ==(Vector2 a, Vector2 b) => a.X.Equals(b.X) && a.Y.Equals(b.Y);

        /// <summary>值不等。</summary>
        public static bool operator !=(Vector2 a, Vector2 b) => !(a == b);

        /// <inheritdoc />
        public bool Equals(Vector2 other) => this == other;

        /// <inheritdoc />
        public override bool Equals(object? obj) => obj is Vector2 other && Equals(other);

        /// <inheritdoc />
        public override int GetHashCode() => HashCode.Combine(X, Y);

        /// <summary>调试输出，形如 <c>(1.00, 2.00)</c>。</summary>
        public override string ToString() =>
            string.Format(CultureInfo.InvariantCulture, "({0:F2}, {1:F2})", X, Y);
    }
}
