using System;
using System.Globalization;

namespace ShitEngine
{
    /// <summary>
    /// 矩形（<c>float</c> 精度），对应 C++ 侧的 <c>Shit::Rect</c>。
    /// </summary>
    /// <remarks>
    /// <b>布局必须与 C++ 逐字节一致</b>：C++ 的 <c>Rect</c> 是 <c>x, y, w, h</c> 四个连续
    /// <c>float</c>（共 16 字节），与 <c>Color</c> 一样是「按字段顺序直读」的类型。
    /// 分量名不改成 <c>Width/Height</c>：C++ 侧就是 <c>w</c>/<c>h</c>，
    /// JSON 落盘形状也是 <c>[x, y, w, h]</c>（见 <c>FieldCodec</c>），
    /// 名字一改就要在序列化层做一次映射，反而多一处可能漏的地方。
    /// </remarks>
    public readonly struct Rect : IEquatable<Rect>
    {
        /// <summary>左上角 X。</summary>
        public float X { get; }

        /// <summary>左上角 Y。</summary>
        public float Y { get; }

        /// <summary>宽。</summary>
        public float W { get; }

        /// <summary>高。</summary>
        public float H { get; }

        /// <summary>构造矩形。</summary>
        public Rect(float x, float y, float w, float h)
        {
            X = x;
            Y = y;
            W = w;
            H = h;
        }

        /// <summary>全零矩形。</summary>
        public static Rect Zero => default;

        /// <summary>左边界。</summary>
        public float Left => X;

        /// <summary>上边界。</summary>
        public float Top => Y;

        /// <summary>右边界（不含）。</summary>
        public float Right => X + W;

        /// <summary>下边界（不含）。</summary>
        public float Bottom => Y + H;

        /// <summary>中心点。</summary>
        public Vector2 Center => new Vector2(X + (W * 0.5f), Y + (H * 0.5f));

        /// <summary>尺寸。</summary>
        public Vector2 Size => new Vector2(W, H);

        /// <summary>点是否落在矩形内（左上含、右下不含，与 SDL 命中测试一致）。</summary>
        public bool Contains(Vector2 point) =>
            point.X >= X && point.X < X + W && point.Y >= Y && point.Y < Y + H;

        /// <summary>值相等（逐分量精确比较）。</summary>
        public static bool operator ==(Rect a, Rect b) =>
            a.X.Equals(b.X) && a.Y.Equals(b.Y) && a.W.Equals(b.W) && a.H.Equals(b.H);

        /// <summary>值不等。</summary>
        public static bool operator !=(Rect a, Rect b) => !(a == b);

        /// <inheritdoc />
        public bool Equals(Rect other) => this == other;

        /// <inheritdoc />
        public override bool Equals(object? obj) => obj is Rect other && Equals(other);

        /// <inheritdoc />
        public override int GetHashCode() => HashCode.Combine(X, Y, W, H);

        /// <summary>调试输出，形如 <c>Rect(0.00, 0.00, 32.00, 32.00)</c>。</summary>
        public override string ToString() =>
            string.Format(CultureInfo.InvariantCulture, "Rect({0:F2}, {1:F2}, {2:F2}, {3:F2})", X, Y, W, H);
    }
}
