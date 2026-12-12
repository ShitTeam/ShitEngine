#include "ShitEngine/Core/pch.h"
#include "ShitEngine/GameObject/Prefab.h"

#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/Scene/Scene.h"
#include "ShitEngine/Component/TransformComponent.h"
#include "ShitEngine/Reflection/TypeRegistry.h"
#include "ShitEngine/Reflection/FieldCodec.h"
#include "ShitEngine/Core/Log.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace Shit {

namespace {

using json = nlohmann::json;

/// @brief 旧格式字符串载体的 JSON 解析（失败返回 null，不抛异常）
json parseCarrierJson(const json& raw) {
    if (!raw.is_string()) return json();
    try {
        return json::parse(raw.get<std::string>());
    } catch (...) {
        return json();
    }
}

/**
 * @brief 把旧版「字符串载体」字段迁移成 Phase 1.6 的容器字段格式
 *
 * 为什么需要它：1.6 之前三处变长数据是「反射 std::string + 手写 JSON/CSV 解析」，
 * 1.6 之后改成真正的容器字段。旧 `.scene` 里仍然是 `m_animatorData` /
 * `m_clipsData` / `m_gridData` 这些键，而新代码只认 `m_states` / `m_clips` /
 * `m_tiles`——**不做迁移的话，打开旧场景就是静默丢数据**（键被忽略、
 * 不报错、不崩溃，看起来"场景还在"，但动画/瓦片全没了）。
 *
 * 迁移放在序列化层而不是组件里：组件不需要知道旧格式长什么样（否则每退役
 * 一处载体，组件类里就永久留下一份历史遗留的解析代码）。转换后旧键被**删除**，
 * 因此再保存时写出的就是新格式，迁移只发生一次。
 *
 * 注意 `m_animatorData` 的旧 JSON 是三张表包在一个对象里，这里拆成三个容器字段；
 * `m_clipsData` 本身已是数组；`m_gridData` 是 CSV（含尺寸头 [cols,rows,...]）。
 *
 * **这里按类型名比较是有意为之，不是白名单回潮**。Phase 1.4 删掉的两份重复白名单
 * 回答的是"这个字段怎么读写"（每加一种字段类型都要改，**必须**收敛到 `FieldKind`）；
 * 这里的回答是"这个类型**曾经**用过什么旧键名"（一次性历史事实，不会随新字段类型
 * 增长而增长）。把它塞进 `FieldKind` 或 `FieldMeta` 反而更糟：那会让引擎内核永久
 * 携带一份只服务于旧存档的迁移表，且每新增一个退役载体就要改反射元数据结构。
 * 迁移层是唯一应该知道旧格式的地方，组件与 `FieldKind` 都不该知道。
 */
void migrateLegacyCarrierFields(const std::string& typeName, json& fields) {
    if (!fields.is_object()) return;

    // ── Tilemap::m_gridData → m_tiles ──
    if (typeName == "Tilemap") {
        if (fields.contains("m_gridData") && !fields.contains("m_tiles")) {
            const json data = fields["m_gridData"];
            if (data.is_string()) {
                // 格式：cols,rows,id0,id1,...（与旧 parseGridData 一致）
                json tiles = json::array();
                std::string csv = data.get<std::string>();
                std::vector<long long> values;
                size_t pos = 0;
                while (pos <= csv.size()) {
                    const size_t comma = csv.find(',', pos);
                    const std::string token = csv.substr(pos, comma == std::string::npos
                                                                    ? std::string::npos
                                                                    : comma - pos);
                    if (!token.empty()) {
                        try {
                            values.push_back(std::stoll(token));
                        } catch (...) {
                            values.push_back(-1);
                        }
                    }
                    if (comma == std::string::npos) break;
                    pos = comma + 1;
                }
                if (values.size() >= 2) {
                    // 旧格式的头两个数是网格尺寸。**尺寸也要搬过去**，否则新
                    // 容器里的瓦片数与 m_gridWidth×m_gridHeight 对不上，
                    // ensureTileBuffer 会把多出来的部分截掉。
                    const long long cols = values[0] > 0 ? values[0] : 0;
                    const long long rows = values[1] > 0 ? values[1] : 0;
                    fields["m_gridWidth"]  = cols;
                    fields["m_gridHeight"] = rows;
                    // 负值经 size_t 回绕会 resize 出天文数字；这里已限制为非负
                    const size_t expected = static_cast<size_t>(cols) * static_cast<size_t>(rows);
                    const size_t avail = values.size() - 2;
                    for (size_t i = 0; i < expected; ++i) {
                        tiles.push_back(i < avail ? values[2 + i] : -1);
                    }
                }
                fields["m_tiles"] = std::move(tiles);
            }
            fields.erase("m_gridData");
        }
    }

    // ── AnimationComponent::m_clipsData → m_clips ──
    if (typeName == "AnimationComponent") {
        if (fields.contains("m_clipsData") && !fields.contains("m_clips")) {
            json arr = parseCarrierJson(fields["m_clipsData"]);
            if (arr.is_array()) fields["m_clips"] = std::move(arr);
            fields.erase("m_clipsData");
        }
    }

    // ── Animator::m_animatorData → m_states / m_params / m_transitions ──
    if (typeName == "Animator") {
        if (fields.contains("m_animatorData")) {
            const json root = parseCarrierJson(fields["m_animatorData"]);
            if (root.is_object()) {
                for (const char* key : { "states", "params", "transitions" }) {
                    json target = json::array();
                    if (root.contains(key) && root[key].is_array()) {
                        target = root[key];
                    }
                    std::string fieldName = "m_";
                    fieldName += key;
                    if (!fields.contains(fieldName)) {
                        fields[fieldName] = std::move(target);
                    }
                }
            }
            fields.erase("m_animatorData");
        }
    }
}

} // namespace

// ═══════════════════════════════════════════
// Prefab
// ═══════════════════════════════════════════

Prefab Prefab::Capture(GameObject* source) {
    Prefab p;
    if (!source) return p;

    // 组件顺序必须**确定**：GameObject 内部用 unordered_map<uint32_t typeId, ...> 存组件，
    // 迭代顺序取决于哈希与桶布局——同一份场景 save→load→save 后顺序会翻转，导致：
    //   ① .scene 文件产生无意义 diff（版本控制噪音）；
    //   ② 编辑器的脏检查（快照 JSON 深比较）把"没改任何东西"判成 dirty；
    //   ③ 撤销栈把一次真实编辑放大成"整个组件块重排"。
    // 按类型名排序后再输出，保证序列化结果与内存容器顺序无关。
    // （注意：换成 typeId 键后迭代顺序**更**不稳定——ID 随注册顺序增长，
    //  不同启动路径下同一个组件的 ID 可能不同，所以这里的排序不是可选优化。）
    std::vector<Component*> components;
    components.reserve(source->getComponents().size());
    source->forEachComponent([&components](Component* comp) {
        if (comp) components.push_back(comp);
    });
    std::sort(components.begin(), components.end(),
              [](Component* a, Component* b) {
                  // Phase 3.2：走 `getTypeInfo()`，托管脚本组件才能按自己的类型名排序
                  //（用 RTTI 的话所有脚本都是 "ManagedComponent"，排序退化成不稳定排序，
                  //  于是 save→load→save 又会出现顺序翻转——正是这段注释上面列的三条危害）。
                  const TypeInfo* ta = a ? a->getTypeInfo() : nullptr;
                  const TypeInfo* tb = b ? b->getTypeInfo() : nullptr;
                  // 未反射组件会被下方跳过；用空 view 保持严格弱序（不绑临时对象）
                  const std::string_view na = ta ? std::string_view(ta->name) : std::string_view();
                  const std::string_view nb = tb ? std::string_view(tb->name) : std::string_view();
                  return na < nb;
              });

    for (Component* comp : components) {
        const TypeInfo* ti = comp ? comp->getTypeInfo() : nullptr;
        if (!ti) continue;  // 未反射组件无法克隆，跳过

        ComponentData data;
        data.typeName = ti->name;
        data.uuid     = comp->getUuid();   // P20: 持久 ID 随预制体记录（引用字段寻址）
        data.fields = json::object();

        for (const auto& field : ti->fields) {
            // readOnly 字段默认不入预制体（runtime/派生状态）；序列化载体字段
            //（serializeAlways）豁免——否则载体不落盘（Tilemap::m_gridData 曾因
            // 标 readOnly 导致每次保存丢全部瓦片）。判定见 FieldCodec::ShouldSerialize。
            if (!FieldCodec::ShouldSerialize(field)) continue;
            json v = FieldCodec::ToJson(field, comp);
            if (!v.is_null()) {
                data.fields[field.name] = v;
            }
        }

        // 反射属性（SHIT_PROPERTY getter/setter 对，如 SpriteRenderer 的 sourceRect/flipped）
        // Phase 1.4：改走 FieldCodec 的属性入口，Prefab 不再维护第二份类型白名单
        for (const auto& prop : ti->properties) {
            json v = FieldCodec::ToJson(prop, comp);
            if (!v.is_null()) {
                data.properties[prop.name] = v;
            }
        }
        p.m_components.push_back(std::move(data));
    }
    return p;
}

Prefab Prefab::FromJson(const json& j) {
    Prefab p;
    if (!j.is_array()) {
        ST_CORE_WARN("[Prefab] FromJson: 顶层不是数组，返回空预制体");
        return p;
    }
    for (const auto& entry : j) {
        if (!entry.is_object()) continue;
        ComponentData data;
        if (entry.contains("type") && entry["type"].is_string()) {
            data.typeName = entry["type"].get<std::string>();
        }
        // P20: 可选恢复组件 UUID（旧 .scene 无该字段 → 0，加载时现场分配）
        if (entry.contains("uuid") && entry["uuid"].is_number_unsigned()) {
            data.uuid = entry["uuid"].get<uint64_t>();
        }
        data.fields = (entry.contains("fields") && entry["fields"].is_object())
            ? entry["fields"] : json::object();
        data.properties = (entry.contains("properties") && entry["properties"].is_object())
            ? entry["properties"] : json::object();
        // 旧版字符串载体 → Phase 1.6 容器字段（只在这里做一次，之后存的就是新格式）
        if (!data.typeName.empty()) {
            migrateLegacyCarrierFields(data.typeName, data.fields);
        }
        if (!data.typeName.empty()) {
            p.m_components.push_back(std::move(data));
        }
    }
    return p;
}

json Prefab::toJson() const {
    json j = json::array();
    for (const auto& c : m_components) {
        j.push_back({ { "type", c.typeName }, { "uuid", c.uuid },
                      { "fields", c.fields }, { "properties", c.properties } });
    }
    return j;
}

void Prefab::apply(GameObject* go) const {
    applyInternal(go, true);
}

void Prefab::applyInternal(GameObject* go, bool restoreUuid) const {
	    if (!go) return;

	    // 反射工厂创建 + 字段拷贝
	    for (const auto& data : m_components) {
	        const TypeInfo* ti = TypeRegistry::Get(data.typeName);
	        if (!ti) {
	            ST_CORE_WARN("[Prefab] 实例化时找不到反射类型 {}", data.typeName);
	            continue;
	        }

	        // 先检查 GameObject 是否已有同类型组件。若有，直接把字段写入已有组件，
	        // 避免 addComponentInstance 丢弃新实例导致字段写入丢失。
	        Component* existing = nullptr;
	        for (auto& [id, comp] : go->getComponents()) {
	            if (comp) {
	                // Phase 3.2：走 `getTypeInfo()`，否则托管脚本组件反查类型名永远
	                // 得到 "ManagedComponent"，重开场景时会被判成"不同类型"而重复挂载。
	                const TypeInfo* existingTi = comp->getTypeInfo();
	                if (existingTi && existingTi->name == data.typeName) {
	                    existing = comp.get();
	                    break;
	                }
	            }
	        }

                if (existing) {
                    // 字段写入已有组件
                    for (const auto& [fieldName, value] : data.fields.items()) {
                        for (const auto& field : ti->fields) {
                            if (field.name == fieldName) {
                                if (!FieldCodec::FromJson(field, existing, value)) {
                                    ST_CORE_WARN("[Prefab] 字段 {}.{} 无法从 JSON 恢复", data.typeName, fieldName);
                                }
                                break;
                            }
                        }
                    }
                    existing->onAfterDeserialize();
                    applyProperties(ti, data, existing);
                    continue;
                }

	        Component* comp = static_cast<Component*>(ti->Create());
	        if (!comp) {
	            ST_CORE_WARN("[Prefab] 类型 {} 无工厂（抽象类？），跳过", data.typeName);
	            continue;
	        }
	        for (const auto& [fieldName, value] : data.fields.items()) {
	            for (const auto& field : ti->fields) {
	                if (field.name == fieldName) {
	                    if (!FieldCodec::FromJson(field, comp, value)) {
	                        ST_CORE_WARN("[Prefab] 字段 {}.{} 无法从 JSON 恢复", data.typeName, fieldName);
	                    }
	                    break;
	                }
	            }
	        }
	        // P20: 恢复持久 UUID。必须在 addComponentInstance 挂载（组件 UUID 入场景索引）
	        // 之前设置，保证索引键是最终 UUID；运行时实例化（restoreUuid=false）保留
	        // 构造时随机 ID，避免复制出的多个实例共享同一 UUID 导致引用串线。
	        if (restoreUuid && data.uuid != 0) {
	            comp->setUuid(data.uuid);
	        }
                // 反序列化钩子：字段已直写，通知组件重建依赖引擎状态的内部数据（如纹理加载）。
                if (Component* attached = go->addComponentInstance(comp)) {
                    attached->onAfterDeserialize();
                    // 属性经 setter 恢复：须在 onAfterDeserialize 之后（如 sourceRect
                    // 物化依赖已加载的纹理尺寸）
                    applyProperties(ti, data, attached);
                }
            }
    }

void Prefab::applyProperties(const TypeInfo* ti, const ComponentData& data, Component* comp) const {
    for (const auto& [propName, value] : data.properties.items()) {
        for (const auto& prop : ti->properties) {
            if (prop.name == propName) {
                if (!FieldCodec::FromJson(prop, comp, value)) {
                    ST_CORE_WARN("[Prefab] 属性 {}.{} 无法从 JSON 恢复", data.typeName, propName);
                }
                break;
            }
        }
    }
}

GameObject* Prefab::instantiate(Scene* scene, const std::string& name) const {
    if (!scene) return nullptr;
    auto* go = scene->createGameObject(name.empty() ? "PrefabInstance" : name);
    applyInternal(go, false);   // 运行时实例化：uuid 全部现场分配，防跨实例引用串线
    // 兜底：确保 GameObject 有 TransformComponent（多数系统依赖）
    if (!go->hasComponent<TransformComponent>()) {
        go->addComponent<TransformComponent>();
    }
    return go;
}

} // namespace Shit
