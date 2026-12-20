#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Scene/SceneSerializer.h"

#include "ShitEngine/Scene/Scene.h"
#include "ShitEngine/GameObject/GameObject.h"
#include "ShitEngine/GameObject/Prefab.h"
#include "ShitEngine/Component/TransformComponent.h"
#include "ShitEngine/Component/CameraComponent.h"
#include "ShitEngine/Core/Log.h"
#include "ShitEngine/Reflection/TypeRegistry.h"
#include "ShitEngine/Reflection/FieldCodec.h"
#include "ShitEngine/Reflection/TypeInfo.h"

#include <algorithm>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace Shit {

namespace {

using json = nlohmann::json;

constexpr int kSceneVersion = SceneSerializer::kVersion;

/// 默认系统（Scene::init 自动注册的固定集合）。
/// 它们是场景的基础设施：syncSceneSystems 不会因为文件里没列就移除它们；
/// 落盘时**只有带反射字段的默认系统**会写入（PhysicsSystem2D 的重力/像素比例），
/// 没有反射字段的（Behavior/Render/UI）不写，保持旧文件紧凑。
const std::unordered_set<std::string> kDefaultSystemNames = {
	"BehaviorSystem", "PhysicsSystem2D", "RenderSystem", "UIRenderSystem"
};

/// 序列化系统实例的反射字段为 JSON 对象（字段编解码统一走 FieldCodec）
json serializeSystemFields(System* system) {
	json fields = json::object();
	const TypeInfo* ti = TypeRegistry::Get(std::type_index(typeid(*system)));
	if (!ti) return fields;
	for (const auto& f : ti->fields) {
		if (!FieldCodec::ShouldSerialize(f)) continue;
		json v = FieldCodec::ToJson(f, system);
		if (!v.is_null()) fields[f.name] = std::move(v);
	}
	return fields;
}

/// 反序列化 JSON 字段到系统实例（FieldCodec 内部已做类型守卫，不抛异常）
void deserializeSystemFields(System* system, const json& fields) {
	if (!fields.is_object()) return;
	const TypeInfo* ti = TypeRegistry::Get(std::type_index(typeid(*system)));
	if (!ti) return;
	for (const auto& f : ti->fields) {
		auto it = fields.find(f.name);
		if (it != fields.end() && !it->is_null()) {
			if (!FieldCodec::FromJson(f, system, *it)) {
				ST_CORE_WARN("[SceneSerializer] 系统字段 {} 无法从 JSON 恢复", f.name);
			}
		}
	}
}

/// @brief 若场景中没有已启用的相机，补一个默认 game_camera（否则渲染不出画面）
void ensureDefaultCamera(Scene* scene) {
	if (!scene) return;

	// 创建即入容器，hasEnabledCamera 扫到的就是场景全部对象
	if (scene->hasEnabledCamera()) return;

	// 兼容：编辑器双 pass 渲染轮流改相机 enabled，旧版本可能把 game_camera
	// 序列化成禁用态——此时复用同名相机对象并启用，而不是再建一个，
	// 否则场景出现两个 game_camera 后「同一画面渲染两遍」（对象显示双份）。
	if (GameObject* existing = scene->findGameObjectByName("game_camera")) {
		if (auto* cam = existing->getComponent<CameraComponent>()) {
			cam->setEnabled(true);
			ST_CORE_WARN("[SceneSerializer] 已启用被保存为禁用态的 game_camera（复用，不新建重复相机）");
			return;
		}
	}

	auto* gc = scene->createGameObject("game_camera");
	gc->addComponent<TransformComponent>();
	gc->addComponent<CameraComponent>();
	ST_CORE_WARN("[SceneSerializer] 场景没有可用相机，已自动补 game_camera");
}

} // namespace

/// 同步场景系统列表：期望 = 默认系统 ∪ 文件列出系统；停用多余的非默认系统，注册缺失的。
static void syncSceneSystems(const json& doc, Scene* scene) {
	if (!scene) return;
	if (!doc.is_object() || !doc.contains("systems") || !doc["systems"].is_array()) {
		// 旧文件无 systems 字段 → 不做任何改动（已存在的非默认系统保留）
		return;
	}

	// 期望集合
	std::unordered_set<std::string> desired = kDefaultSystemNames;
	for (const auto& entry : doc["systems"]) {
		if (entry.is_object() && entry.contains("type") && entry["type"].is_string()) {
			desired.insert(entry["type"].get<std::string>());
		}
	}

	// 停用当前多余的非默认系统
	for (const auto& name : scene->getRegisteredSystemTypeNames()) {
		if (desired.count(name)) continue;
		if (kDefaultSystemNames.count(name)) continue; // 默认系统不操作
		scene->unregisterSystem(name);
	}
	// 立即处理移除队列：确保 hasSystem 不会返回已标记移除的系统（防字段恢复跳过）
	scene->flushPendingSystemRemovals();

	// 注册缺失的期望系统 + 恢复字段（含已注册的系统也要恢复字段）。
	// 默认系统也走这里：文件里列出的默认系统（如带自定义重力的 PhysicsSystem2D）
	// 字段必须恢复——旧实现 `kDefaultSystemNames.count(name) → continue` 会让
	// 这些字段在「PhysicsSystem2D 变成默认系统」后静默丢失。
	for (const auto& entry : doc["systems"]) {
		if (!entry.is_object()) continue;
		const std::string name = entry.value("type", "");
		if (name.empty()) continue;

		System* sys = nullptr;
		if (scene->hasSystem(name)) {
			sys = scene->getSystem(name);  // 已注册（默认系统等），复用并恢复字段
		} else {
			sys = scene->registerSystem(name);  // 新注册
		}
		if (sys && entry.contains("fields")) {
			deserializeSystemFields(sys, entry["fields"]);
			sys->onFieldChanged("");  // 通知系统所有字段已变更
		}
	}
}

bool SceneSerializer::checkVersion(const json& doc, std::string* error) {
	const auto fail = [error](std::string msg) {
		if (error) *error = std::move(msg);
		return false;
	};

	if (!doc.is_object()) return fail("文档顶层不是 JSON 对象");

	// 无 version：历史 v1 文件，可读（v1 无 parent 字段 → 全部按根对象加载）
	if (!doc.contains("version")) return true;

	const auto& v = doc["version"];
	if (!v.is_number_integer()) return fail("version 字段不是整数");

	const int64_t version = v.get<int64_t>();
	if (version < kMinSupportedVersion) {
		return fail(fmt::format("场景版本 {} 过旧（最低支持 {}）", version, kMinSupportedVersion));
	}
	if (version > kVersion) {
		// 关键：明确拒绝而不是静默误解析。旧引擎读新文件时字段语义可能已变，
		// 静默部分解析会把看不懂的字段当默认值，保存后即造成用户数据丢失。
		return fail(fmt::format(
			"场景版本 {} 高于当前引擎支持的最高版本 {}，请使用更新版本的 ShitEngine 打开",
			version, kVersion));
	}
	return true;
}

json SceneSerializer::toJson(Scene* scene, const std::vector<std::string>& excludeNames) {
	json doc;
	doc["version"] = kSceneVersion;
	json objects = json::array();
	if (!scene) return doc;

	// 被排除的对象（如编辑器相机）：自身不落盘，子对象提升为根
	std::unordered_set<GameObject*> excluded;
	for (auto& go : scene->getGameObjects()) {
		if (std::find(excludeNames.begin(), excludeNames.end(), go->getName()) != excludeNames.end())
			excluded.insert(go.get());
	}

	// 后序遍历（父先于子）DFS 分配数组下标，保证父对象的 parent 下标必然已存在
	std::unordered_map<GameObject*, int> indexOf;
	std::function<void(GameObject*)> walk = [&](GameObject* go) {
		if (excluded.count(go)) {
			for (auto* child : go->getChildren()) walk(child);  // 子对象提升为根
			return;
		}
		indexOf[go] = static_cast<int>(objects.size());

		json entry;
		entry["name"] = go->getName();
		if (!go->getTag().empty()) entry["tag"] = go->getTag();   // 空标签/启用态不写，保持旧文件兼容
		if (!go->isActive()) entry["active"] = false;
		GameObject* parent = go->getParent();
		const bool parentExcluded = parent && excluded.count(parent);
		entry["parent"] = (parent && !parentExcluded) ? indexOf.at(parent) : -1;
		entry["data"] = Prefab::Capture(go).toJson();
		objects.push_back(std::move(entry));

		for (auto* child : go->getChildren()) walk(child);
	};

	// 根 = 无父或父被排除的对象（父先于子在 DFS 中天然成立）
	for (auto& go : scene->getGameObjects()) {
		GameObject* g = go.get();
		if (excluded.count(g)) continue;
		GameObject* parent = g->getParent();
		const bool parentExcluded = parent && excluded.count(parent);
		if (!parent || parentExcluded) walk(g);
	}

doc["objects"] = std::move(objects);

		// 系统列表：默认系统里没有反射字段的（Behavior/Render/UI）不落盘；
		// 默认系统带反射字段的（PhysicsSystem2D 的重力/像素比例）必须落盘，否则
		// 用户改过的物理设置会丢。非默认系统照旧全部落盘（即使没有字段）。
		json systemsList = json::array();
		for (const auto& name : scene->getRegisteredSystemTypeNames()) {
			System* sys = scene->getSystem(name);
			json fields = sys ? serializeSystemFields(sys) : json::object();
			if (kDefaultSystemNames.count(name) && fields.empty()) continue;
			json sysEntry;
			sysEntry["type"] = name;
			// 序列化反射字段（如 PhysicsSystem2D 的 m_gravity 等）
			if (!fields.empty()) sysEntry["fields"] = std::move(fields);
			systemsList.push_back(std::move(sysEntry));
		}
		if (!systemsList.empty()) doc["systems"] = std::move(systemsList);

		return doc;
	}

	json SceneSerializer::toJson(GameObject* root) {
	json doc;
	doc["version"] = kSceneVersion;
	json objects = json::array();
	if (!root) return doc;

	// 子树 DFS（父先于子）：根对象 parent=-1，子树内按数组下标引用
	std::unordered_map<GameObject*, int> indexOf;
	std::function<void(GameObject*)> walk = [&](GameObject* go) {
		indexOf[go] = static_cast<int>(objects.size());
		json entry;
		entry["name"] = go->getName();
		if (!go->getTag().empty()) entry["tag"] = go->getTag();   // 空标签/启用态不写，保持旧文件兼容
		if (!go->isActive()) entry["active"] = false;
		GameObject* parent = go->getParent();
		entry["parent"] = (go != root && parent) ? indexOf.at(parent) : -1;
		entry["data"] = Prefab::Capture(go).toJson();
		objects.push_back(std::move(entry));
		for (auto* child : go->getChildren()) walk(child);
	};
	walk(root);

	doc["objects"] = std::move(objects);
	return doc;
}

void SceneSerializer::fromJson(const json& doc, Scene* scene) {
		if (!scene) return;

		// 版本校验必须先于任何破坏性操作：调用方（编辑器/Runtime）通常已清场，
		// 若此处静默误解析，等于"旧对象已删、新对象载错"。不兼容直接返回，场景不变。
		if (std::string error; !checkVersion(doc, &error)) {
			ST_CORE_ERROR("[SceneSerializer] 拒绝加载场景：{}", error);
			return;
		}

		// 先同步系统列表（确保文件里列出的非默认系统/字段在对象加载前就绪；
		// 默认系统已由 Scene::init 注册）
		syncSceneSystems(doc, scene);

		if (!doc.is_object() || !doc.contains("objects") || !doc["objects"].is_array()) {
		ST_CORE_WARN("[SceneSerializer] fromJson: 缺少 objects 数组，仅做相机兜底");
		ensureDefaultCamera(scene);
		return;
	}

	const json& objects = doc["objects"];
	std::vector<GameObject*> created;
	created.reserve(objects.size());

	// 1) 逐对象创建 + 反射组件恢复
	// 非法条目以 nullptr 占位：第 2 步按 objects 数组下标索引 created，
	// 不占位会使后续对象整体前移、parent 引用全部错位一格
	for (const auto& obj : objects) {
		if (!obj.is_object()) {
			ST_CORE_WARN("[SceneSerializer] 跳过非法对象条目");
			created.push_back(nullptr);
			continue;
		}
		const std::string name = obj.value("name", "Object");
		auto* go = scene->createGameObject(name);
		go->setTag(obj.value("tag", ""));            // 对象级属性（旧文件无字段 → 空标签）
		go->setActive(obj.value("active", true));    // 旧文件无字段 → 默认启用（no-op）
		if (obj.contains("data") && obj["data"].is_array())
			Prefab::FromJson(obj["data"]).apply(go);
		// 兜底 TransformComponent（多数系统依赖；与 Prefab::instantiate 行为一致）
		if (!go->hasComponent<TransformComponent>())
			go->addComponent<TransformComponent>();
		created.push_back(go);
	}

	// 2) 层级重建：parent = objects 数组下标（v1 文件无 parent 字段 → 根对象）
	for (size_t i = 0; i < objects.size() && i < created.size(); ++i) {
			const auto& obj = objects[i];
			if (!created[i]) continue;   // 非法条目占位
			int parentIdx = (obj.contains("parent") && obj["parent"].is_number())
				? obj["parent"].get<int>() : -1;
			if (parentIdx >= 0 && parentIdx < static_cast<int>(created.size()) && parentIdx != static_cast<int>(i)) {
				if (created[static_cast<size_t>(parentIdx)])   // 父对象为非法占位时保持根级
					created[i]->setParent(created[static_cast<size_t>(parentIdx)]);
			}
		}

		// 3) 相机兜底
		ensureDefaultCamera(scene);
	}

} // namespace Shit
