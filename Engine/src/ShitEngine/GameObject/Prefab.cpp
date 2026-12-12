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
                  const TypeInfo* ta = TypeRegistry::Get(std::type_index(typeid(*a)));
                  const TypeInfo* tb = TypeRegistry::Get(std::type_index(typeid(*b)));
                  // 未反射组件会被下方跳过；用空 view 保持严格弱序（不绑临时对象）
                  const std::string_view na = ta ? std::string_view(ta->name) : std::string_view();
                  const std::string_view nb = tb ? std::string_view(tb->name) : std::string_view();
                  return na < nb;
              });

    for (Component* comp : components) {
        const TypeInfo* ti = TypeRegistry::Get(std::type_index(typeid(*comp)));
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
	                const TypeInfo* existingTi = TypeRegistry::Get(std::type_index(typeid(*comp)));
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
