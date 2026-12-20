using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;
using System.Text.Json;

using ShitEngine.Reflection;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// <see cref="FieldValue"/> ↔ JSON 的托管实现 —— 与 C++ <c>Shit::FieldCodec</c>
    /// **逐 kind 同形**。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么这份映射必须逐字节对齐 C++ 侧。</b> 引擎收到本类产出的 JSON 后，
    /// 直接喂给 <c>FieldCodec::FromJson(kind, j)</c>；反过来写字段时也一样。
    /// 任何形状不一致都会让那个字段**静默失效**——不是崩溃，而是"设了没效果"
    /// 或"存了读不回来"。这正是 <c>ShitScriptHostApi.h</c> 末尾那段
    /// 「字段值 JSON 契约」存在的理由，也是这里每个 case 都写清形状的原因。
    /// </para>
    /// <para>
    /// <b>最容易写错的三处</b>（都真实踩过）：
    /// <list type="number">
    /// <item><c>Vector2</c> 是 <c>[x, y]</c> **数组**，不是 <c>{"x":..,"y":..}</c>
    /// 对象。写错成对象会得到「字段无法从 JSON 恢复」的警告。</item>
    /// <item><c>Color</c> 是 <c>[r, g, b, a]</c> 四个 **0..255 整数**，
    /// 不是 <c>glm::vec4</c> 的浮点，也不是 <c>[0..1]</c> 归一化。</item>
    /// <item><c>UInt64</c> 必须原样输出整数。经 <c>double</c> 中转会让
    /// 超过 2^53 的组件 UUID 静默丢精度 —— 那会让 <c>ComponentRef</c>
    /// 指向错误的对象。</item>
    /// </list>
    /// </para>
    /// </remarks>
    internal static class FieldJson
    {
        /// <summary>
        /// <see cref="FieldValue"/> → JSON 文本。
        /// </summary>
        /// <param name="value">字段值。</param>
        /// <returns>JSON 文本；不可表示时返回 <see langword="null"/>。</returns>
        internal static string? ToJson(FieldValue value)
        {
            if (value is null) return null;
            return value.Kind switch
            {
                FieldKind.Bool => value.Bool ? "true" : "false",
                FieldKind.Int32 => value.Int64.ToString(CultureInfo.InvariantCulture),
                FieldKind.Int64 => value.Int64.ToString(CultureInfo.InvariantCulture),
                FieldKind.UInt32 => value.UInt64.ToString(CultureInfo.InvariantCulture),
                FieldKind.UInt64 => value.UInt64.ToString(CultureInfo.InvariantCulture),
                FieldKind.Float => FloatText((float)value.Double),
                FieldKind.Double => value.Double.ToString("R", CultureInfo.InvariantCulture),
                FieldKind.String => Quote(value.String),
                FieldKind.AssetRef => Quote(value.String),
                FieldKind.Enum => value.Int64.ToString(CultureInfo.InvariantCulture),
                FieldKind.ComponentRef => value.UInt64.ToString(CultureInfo.InvariantCulture),
                FieldKind.Vector2 => $"[{FloatText(value.Vector2.X)},{FloatText(value.Vector2.Y)}]",
                FieldKind.Color =>
                    $"[{value.Color.Red},{value.Color.Green},{value.Color.Blue},{value.Color.Alpha}]",
                FieldKind.Rect =>
                    $"[{FloatText(value.Rect.X)},{FloatText(value.Rect.Y)},{FloatText(value.Rect.W)},{FloatText(value.Rect.H)}]",
                FieldKind.Container => ContainerToJson(value),
                FieldKind.Struct => StructToJson(value),
                _ => null,   // Unknown：调用方跳过（与 C++ 侧返回 null 同义）
            };
        }

        /// <summary>
        /// JSON 文本 → <see cref="FieldValue"/>。
        /// </summary>
        /// <param name="kind">目标字段的语义类别（形状校验依据）。</param>
        /// <param name="json">JSON 文本。</param>
        /// <returns>解析结果；形状不符/文本非法时返回 <see cref="FieldValue.Unknown"/>。</returns>
        /// <remarks>
        /// **不抛异常**：这条路径在检查器每帧回读上（引擎 → 托管 → 引擎），
        /// 抛一次就是编辑器红屏。形状不符一律降级为 <see cref="FieldValue.Unknown"/>，
        /// 由调用方（引擎的 <c>FieldCodec</c>）跳过该字段 —— 与 C++ 侧
        /// 「返回 <c>FieldValue{}</c> 让调用方拒绝写入」的策略一致。
        /// </remarks>
        internal static FieldValue FromJson(FieldKind kind, string? json)
        {
            if (string.IsNullOrEmpty(json)) return FieldValue.Unknown;
            try
            {
                using JsonDocument doc = JsonDocument.Parse(json);
                JsonElement root = doc.RootElement;
                return FromElement(kind, root);
            }
            catch (JsonException)
            {
                return FieldValue.Unknown;
            }
        }

        private static FieldValue FromElement(FieldKind kind, JsonElement e)
        {
            switch (kind)
            {
            case FieldKind.Bool:
                return e.ValueKind is JsonValueKind.True or JsonValueKind.False
                    ? FieldValue.FromBool(e.GetBoolean())
                    : FieldValue.Unknown;

            case FieldKind.Int32:
                return e.ValueKind == JsonValueKind.Number && e.TryGetInt32(out int i32)
                    ? FieldValue.FromInt32(i32)
                    : FieldValue.Unknown;

            case FieldKind.Int64:
                return e.ValueKind == JsonValueKind.Number && e.TryGetInt64(out long i64)
                    ? FieldValue.FromInt64(i64)
                    : FieldValue.Unknown;

            case FieldKind.UInt32:
                return e.ValueKind == JsonValueKind.Number && e.TryGetUInt32(out uint u32)
                    ? FieldValue.FromUInt32(u32)
                    : FieldValue.Unknown;

            case FieldKind.UInt64:
                return e.ValueKind == JsonValueKind.Number && e.TryGetUInt64(out ulong u64)
                    ? FieldValue.FromUInt64(u64)
                    : FieldValue.Unknown;

            case FieldKind.Float:
                return e.ValueKind == JsonValueKind.Number
                    ? FieldValue.FromFloat((float)e.GetDouble())
                    : FieldValue.Unknown;

            case FieldKind.Double:
                return e.ValueKind == JsonValueKind.Number
                    ? FieldValue.FromDouble(e.GetDouble())
                    : FieldValue.Unknown;

            case FieldKind.String:
                return e.ValueKind == JsonValueKind.String
                    ? FieldValue.FromString(e.GetString() ?? "")
                    : FieldValue.Unknown;

            case FieldKind.AssetRef:
                return e.ValueKind == JsonValueKind.String
                    ? FieldValue.FromAssetRef(e.GetString() ?? "")
                    : FieldValue.Unknown;

            case FieldKind.Enum:
                return e.ValueKind == JsonValueKind.Number && e.TryGetInt64(out long enumValue)
                    ? FieldValue.FromEnum(enumValue)
                    : FieldValue.Unknown;

            case FieldKind.ComponentRef:
                return e.ValueKind == JsonValueKind.Number && e.TryGetUInt64(out ulong uuid)
                    ? FieldValue.FromComponentRef(uuid)
                    : FieldValue.Unknown;

            case FieldKind.Vector2:
                if (e.ValueKind != JsonValueKind.Array || e.GetArrayLength() < 2) return FieldValue.Unknown;
                return FieldValue.FromVector2(new Vector2(
                    (float)e[0].GetDouble(), (float)e[1].GetDouble()));

            case FieldKind.Color:
                if (e.ValueKind != JsonValueKind.Array || e.GetArrayLength() < 4) return FieldValue.Unknown;
                return FieldValue.FromColor(new Color(
                    e[0].GetByte(), e[1].GetByte(), e[2].GetByte(), e[3].GetByte()));

            case FieldKind.Rect:
                if (e.ValueKind != JsonValueKind.Array || e.GetArrayLength() < 4) return FieldValue.Unknown;
                return FieldValue.FromRect(new Rect(
                    (float)e[0].GetDouble(), (float)e[1].GetDouble(),
                    (float)e[2].GetDouble(), (float)e[3].GetDouble()));

            case FieldKind.Container:
                return ContainerFromJson(e);

            case FieldKind.Struct:
                return StructFromJson(e);

            default:
                return FieldValue.Unknown;
            }
        }

        // ── 容器 ────────────────────────────────────

        private static string? ContainerToJson(FieldValue value)
        {
            if (value.Elements.Count == 0) return "[]";
            var sb = new StringBuilder("[");
            for (int i = 0; i < value.Elements.Count; ++i)
            {
                if (i > 0) sb.Append(',');
                // 元素不可表示时写 null 而不是跳过：跳过会让数组下标与
                // 原容器错位（C++ 侧也是"跳过不写"，但那边元素 kind 已由
                // FieldKindOf 保证可表示，这里多一层防御）。
                string? item = ToJson(value.Elements[i]);
                sb.Append(item ?? "null");
            }

            sb.Append(']');
            return sb.ToString();
        }

        private static FieldValue ContainerFromJson(JsonElement e)
        {
            if (e.ValueKind != JsonValueKind.Array) return FieldValue.Unknown;
            var items = new List<FieldValue>(e.GetArrayLength());
            foreach (JsonElement item in e.EnumerateArray())
            {
                // 元素类型从形状推断（与 C++ FieldCodec 的 Container 分支同策略）：
                // 该入口只有 kind、没有 elementKind，因此只能按形状。
                FieldValue v = InferFromShape(item);
                if (v.Kind == FieldKind.Unknown) continue;
                items.Add(v);
            }

            return FieldValue.FromContainer(items);
        }

        private static FieldValue StructFromJson(JsonElement e)
        {
            if (e.ValueKind != JsonValueKind.Object) return FieldValue.Unknown;
            var members = new List<StructField>();
            foreach (JsonProperty prop in e.EnumerateObject())
            {
                FieldValue v = InferFromShape(prop.Value);
                if (v.Kind == FieldKind.Unknown) continue;   // 未知成员跳过（前向兼容）
                members.Add(new StructField(prop.Name, v));
            }

            return FieldValue.FromStruct(members);
        }

        private static string? StructToJson(FieldValue value)
        {
            if (value.Members.Count == 0) return "{}";
            var sb = new StringBuilder("{");
            bool first = true;
            foreach (StructField m in value.Members)
            {
                string? item = ToJson(m.Value);
                if (item is null) continue;   // 不可表示成员跳过（与 C++ 侧一致）
                if (!first) sb.Append(',');
                first = false;
                sb.Append(Quote(m.Name)).Append(':').Append(item);
            }

            sb.Append('}');
            return sb.ToString();
        }

        /// <summary>
        /// 按 JSON 形状推断 <see cref="FieldValue"/>（容器元素/聚合成员用）。
        /// </summary>
        /// <remarks>
        /// 数字一律推成 <see cref="FieldKind.Int64"/>（整数值无损）；浮点由下游
        /// <c>FieldValueToNative</c> 的宽容转换处理。这与 C++ 侧
        /// <c>InferFieldValueFromShape</c> 的策略逐条相同 —— 两边必须一致，
        /// 否则同一条 JSON 在两侧解析出不同的 kind。
        /// </remarks>
        private static FieldValue InferFromShape(JsonElement e)
        {
            switch (e.ValueKind)
            {
            case JsonValueKind.True:
            case JsonValueKind.False:
                return FieldValue.FromBool(e.GetBoolean());
            case JsonValueKind.String:
                return FieldValue.FromString(e.GetString() ?? "");
            case JsonValueKind.Number:
                return e.TryGetInt64(out long l)
                    ? FieldValue.FromInt64(l)
                    : FieldValue.FromDouble(e.GetDouble());
            case JsonValueKind.Array:
                return ContainerFromJson(e);
            case JsonValueKind.Object:
                return StructFromJson(e);
            default:
                return FieldValue.Unknown;
            }
        }

        // ── 文本辅助 ────────────────────────────────

        /// <summary>
        /// 浮点 → JSON 数字文本。
        /// </summary>
        /// <remarks>
        /// 用 <c>"R"</c>（round-trip）格式保证 parse 回来是同一位模式；而
        /// <c>NaN</c>/<c>Infinity</c> **不是合法 JSON**，写出去会让整份文档
        /// 解析失败（一个 NaN 字段能毁掉整个组件的存档）。因此按 0 输出并
        /// 保持静默 —— 与 C++ 侧 <c>json(float)</c> 的行为一致（nlohmann 也会
        /// 把非有限值写成 null，我们这里取 0 更保守）。
        /// </remarks>
        private static string FloatText(float value)
        {
            if (float.IsNaN(value) || float.IsInfinity(value)) return "0";
            return value.ToString("R", CultureInfo.InvariantCulture);
        }

        /// <summary>字符串 → JSON 字面量（含转义）。</summary>
        private static string Quote(string? value)
        {
            if (string.IsNullOrEmpty(value)) return "\"\"";
            var sb = new StringBuilder(value!.Length + 2);
            sb.Append('"');
            foreach (char c in value)
            {
                switch (c)
                {
                case '"': sb.Append("\\\""); break;
                case '\\': sb.Append("\\\\"); break;
                case '\b': sb.Append("\\b"); break;
                case '\f': sb.Append("\\f"); break;
                case '\n': sb.Append("\\n"); break;
                case '\r': sb.Append("\\r"); break;
                case '\t': sb.Append("\\t"); break;
                default:
                    if (c < ' ')
                    {
                        sb.Append("\\u").Append(((int)c).ToString("x4", CultureInfo.InvariantCulture));
                    }
                    else
                    {
                        // 非 ASCII 原样输出（UTF-8）：中文对象名不该被转成 \uXXXX，
                        // 否则 .scene 可读性全无。JSON 规范允许，nlohmann 也这么读。
                        sb.Append(c);
                    }

                    break;
                }
            }

            sb.Append('"');
            return sb.ToString();
        }
    }
}
