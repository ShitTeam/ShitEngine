using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text.Json;

namespace ShitEngine.Runtime
{
    /// <summary>
    /// 托管包装类与 C ABI JSON 字段访问之间的最小编解码器。
    /// </summary>
    /// <remarks>
    /// 引擎侧字段值统一走 <c>FieldCodec</c>（形状与 <c>.scene</c> 相同）：
    /// 标量是 JSON 原语，Vector2/Color/Rect 是数组，ComponentRef 是 UUID 数字。
    /// 这里只服务包装类的读写，不重复实现字段语义映射。
    /// </remarks>
    internal static class FieldIo
    {
        private static readonly JsonDocumentOptions Options = new JsonDocumentOptions
        {
            AllowTrailingCommas = true,
            CommentHandling = JsonCommentHandling.Skip,
        };

        internal static string FormatFloat(float value) =>
            value.ToString("R", CultureInfo.InvariantCulture);

        internal static string FormatDouble(double value) =>
            value.ToString("R", CultureInfo.InvariantCulture);

        internal static string FormatInt(int value) =>
            value.ToString(CultureInfo.InvariantCulture);

        internal static string FormatUInt(ulong value) =>
            value.ToString(CultureInfo.InvariantCulture);

        internal static string FormatBool(bool value) => value ? "true" : "false";

        internal static string FormatString(string? value) =>
            JsonSerializer.Serialize(value ?? "");

        internal static string FormatVector2(Vector2 value) =>
            "[" + FormatFloat(value.X) + "," + FormatFloat(value.Y) + "]";

        internal static string FormatColor(Color value) =>
            "[" + value.Red.ToString(CultureInfo.InvariantCulture) + "," +
            value.Green.ToString(CultureInfo.InvariantCulture) + "," +
            value.Blue.ToString(CultureInfo.InvariantCulture) + "," +
            value.Alpha.ToString(CultureInfo.InvariantCulture) + "]";

        internal static string FormatRect(Rect value) =>
            "[" + FormatFloat(value.X) + "," + FormatFloat(value.Y) + "," +
            FormatFloat(value.W) + "," + FormatFloat(value.H) + "]";

        internal static string FormatIntArray(IReadOnlyList<int> values)
        {
            var parts = new string[values.Count];
            for (int i = 0; i < values.Count; ++i) parts[i] = FormatInt(values[i]);
            return "[" + string.Join(",", parts) + "]";
        }

        private static JsonElement? Root(string? json)
        {
            if (string.IsNullOrWhiteSpace(json)) return null;
            try
            {
                using JsonDocument doc = JsonDocument.Parse(json, Options);
                return doc.RootElement.Clone();
            }
            catch (JsonException)
            {
                return null;
            }
        }

        internal static float ReadFloat(string? json, float fallback = 0.0f)
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e) return fallback;
            if (e.ValueKind == JsonValueKind.Number && e.TryGetSingle(out float v)) return v;
            if (e.ValueKind == JsonValueKind.Number && e.TryGetDouble(out double d)) return (float)d;
            return fallback;
        }

        internal static int ReadInt(string? json, int fallback = 0)
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e) return fallback;
            if (e.ValueKind == JsonValueKind.Number && e.TryGetInt32(out int v)) return v;
            if (e.ValueKind == JsonValueKind.Number && e.TryGetInt64(out long l)) return (int)l;
            return fallback;
        }

        internal static ulong ReadUInt64(string? json, ulong fallback = 0)
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e) return fallback;
            if (e.ValueKind == JsonValueKind.Number && e.TryGetUInt64(out ulong v)) return v;
            if (e.ValueKind == JsonValueKind.Number && e.TryGetInt64(out long l)) return (ulong)l;
            return fallback;
        }

        internal static bool ReadBool(string? json, bool fallback = false)
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e) return fallback;
            if (e.ValueKind == JsonValueKind.True) return true;
            if (e.ValueKind == JsonValueKind.False) return false;
            return fallback;
        }

        internal static string ReadString(string? json, string fallback = "")
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e) return fallback;
            return e.ValueKind == JsonValueKind.String ? (e.GetString() ?? "") : fallback;
        }

        internal static Vector2 ReadVector2(string? json, Vector2 fallback = default)
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e || e.ValueKind != JsonValueKind.Array || e.GetArrayLength() < 2)
                return fallback;
            return new Vector2(e[0].GetSingle(), e[1].GetSingle());
        }

        internal static Color ReadColor(string? json, Color fallback = default)
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e || e.ValueKind != JsonValueKind.Array || e.GetArrayLength() < 4)
                return fallback;
            return new Color(
                (byte)e[0].GetInt32(), (byte)e[1].GetInt32(),
                (byte)e[2].GetInt32(), (byte)e[3].GetInt32());
        }

        internal static Rect ReadRect(string? json, Rect fallback = default)
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e || e.ValueKind != JsonValueKind.Array || e.GetArrayLength() < 4)
                return fallback;
            return new Rect(e[0].GetSingle(), e[1].GetSingle(), e[2].GetSingle(), e[3].GetSingle());
        }

        internal static int[] ReadIntArray(string? json)
        {
            JsonElement? root = Root(json);
            if (root is not JsonElement e || e.ValueKind != JsonValueKind.Array)
                return Array.Empty<int>();
            var result = new int[e.GetArrayLength()];
            for (int i = 0; i < result.Length; ++i) result[i] = e[i].GetInt32();
            return result;
        }
    }
}
