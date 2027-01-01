#include "ShitEngine/Core/EngineContext.h"
#include "ShitEngine/Reflection/TypeRegistry.h"
#include "ShitEngine/Core/Log.h"

#include <vector>

namespace Shit {

namespace {

} // namespace

TypeRegistry& TypeRegistry::GetInstance() {
	return EngineContext::current().typeRegistry;
}

uint32_t TypeRegistry::allocateTypeId() {
	// 单调递增、永不复用：即使某类型被 unregisterType 卸载，其 ID 也不会被
	// 后来者继承。这样 `.scene` 里记录的 typeId 永远只对应"那一个"类型，
	// 不会出现"插件卸载后重新加载，旧存档的组件被解析成另一个类"的串线。
	//
	// 回绕保护：uint32 够 42 亿个类型，现实中不可能耗尽；但真到那一步时
	// 静默回绕会造成身份串线，故这里直接从 1 重新开始并打 ERROR 让人发现。
	if (m_nextTypeId == 0) {
		ST_CORE_ERROR("[TypeRegistry] typeId 已耗尽（uint32 回绕），身份分配从头开始——"
		              "已加载场景的组件类型可能串线");
		m_nextTypeId = 1;
	}
	return m_nextTypeId++;
}

std::string TypeRegistry::deriveShortName(std::string_view qualifiedName) {
	// "Shit::TransformComponent" → "TransformComponent"
	// "MyGame::Sub::Player"      → "Player"
	const auto pos = qualifiedName.rfind("::");
	if (pos == std::string_view::npos) return std::string(qualifiedName);
	return std::string(qualifiedName.substr(pos + 2));
}

void TypeRegistry::registerType(TypeInfo info) {
	// ── 1) 补全身份字段 ────────────────────────────────
	// qualifiedName 未显式指定时用裸名兜底（插件/旧生成代码路径）。
	// 注意这里**不**自动加 "Shit::" 前缀：引擎的生成代码已经带了裸名，
	// 硬加前缀会让存量 .scene 的裸类型名查找全部落空。
	if (info.qualifiedName.empty()) {
		info.qualifiedName = info.name;
	}
	if (info.name.empty()) {
		info.name = deriveShortName(info.qualifiedName);
	}
	info.source = m_currentSource;  // 标记注册来源（空=引擎，否则=插件名）

	// ── 1.5) 延迟基类名就地解析 ─────────────────────────
	// `ReflectType(...).Base("Behavior")` 再直接 `TypeRegistry::Register(builder.Finish())`
	// 的路径不经过 `TypeInfoBuilder::Register<T>()`（那里才会立刻解析 baseTypeName）。
	// 托管脚本类型正是这条路径（`ScriptBridge::registerManagedTypes`）：漏解析时
	// `baseType` 永久为空，而 Editor「Add Component」菜单（`isComponentDerived`）与
	// ComponentRef 可赋值性检查（`isAssignable`）都沿 `baseType` 链找 `"Component"`
	// → 脚本类型静默地从菜单里消失（真机 E2E 后补修）。注册时统一解析一次，与
	// `TypeInfoBuilder::Register<T>()` 第 388 行同语义；解析不到就留待 `ResolveBases()`。
	if (!info.baseType && !info.baseTypeName.empty()) {
		if (const TypeInfo* resolved = getType(info.baseTypeName)) {
			info.baseType = resolved;
		}
	}

	// ── 2) 已存在同 qualifiedName：就地更新，**保留原 typeId** ──
	// 热重载（插件重编 / 编辑器重载脚本）会重复注册同名类型。保留原 ID 是
	// 关键：已加载场景里组件的身份键（typeId）不能因为一次重载就失效。
	if (auto it = m_nameMap.find(info.qualifiedName); it != m_nameMap.end()) {
		TypeInfo* existing = it->second;
		const uint32_t preservedId = existing->typeId;

		if (existing->typeIndex != std::type_index(typeid(nullptr))) {
			m_typeIndexMap.erase(existing->typeIndex);
		}

		*existing = std::move(info);
		existing->typeId = preservedId;   // 身份不变（注册信息刷新，ID 沿用）

		if (existing->typeIndex != std::type_index(typeid(nullptr))) {
			m_typeIndexMap[existing->typeIndex] = existing;
		}
		m_idMap[existing->typeId] = existing;
		// 裸名索引：同名冲突时保留首个（不覆盖），但同一 qualifiedName 的更新要同步
		m_shortNameMap.emplace(existing->name, existing);
		return;
	}

	// ── 3) 新类型：分配稳定 ID ─────────────────────────
	// 优先级：type_index 预分配 → qualifiedName 历史账本 → 全新分配。
	// 第二条是热重载的关键：插件 DLL 卸载再加载后 typeid 地址会变（新 DLL 的 RTTI），
	// 但 qualifiedName 不变，于是能从账本拿回原 ID，已加载场景的组件仍然认得它。
	if (info.typeIndex != std::type_index(typeid(nullptr))) {
		if (auto orphanIt = m_orphanTypeIds.find(info.typeIndex);
			orphanIt != m_orphanTypeIds.end()) {
			info.typeId = orphanIt->second;
			m_orphanTypeIds.erase(orphanIt);
		}
	}
	if (info.typeId == 0) {
		if (auto ledgerIt = m_stableIdsByName.find(info.qualifiedName);
			ledgerIt != m_stableIdsByName.end()) {
			info.typeId = ledgerIt->second;
		}
	}
	if (info.typeId == 0) {
		info.typeId = allocateTypeId();
	}
	m_stableIdsByName[info.qualifiedName] = info.typeId;

	auto owned = std::make_unique<TypeInfo>(std::move(info));
	TypeInfo* stored = owned.get();
	m_typeStorage.push_back(std::move(owned));

	m_nameMap[stored->qualifiedName] = stored;
	m_idMap[stored->typeId] = stored;

	// 裸名索引：跨命名空间同名时**保留首个**并告警，而不是静默覆盖（AUDIT.md S5）。
	// 裸名只服务 `.scene` 向后兼容与编辑器显示；身份判定一律走 qualifiedName / typeId。
	if (auto shortIt = m_shortNameMap.find(stored->name); shortIt != m_shortNameMap.end()) {
		if (shortIt->second != stored) {
			ST_CORE_WARN("[TypeRegistry] 裸类型名 \"{}\" 已被 \"{}\" 占用，\"{}\" 只能按限定名/typeId 访问"
			             "（.scene 里的裸名将解析到前者）",
			             stored->name, shortIt->second->qualifiedName, stored->qualifiedName);
		}
	} else {
		m_shortNameMap[stored->name] = stored;
	}

	if (stored->typeIndex != std::type_index(typeid(nullptr))) {
		m_typeIndexMap[stored->typeIndex] = stored;
	}
}

const TypeInfo* TypeRegistry::getType(std::string_view name) const {
	// 查找顺序：限定名 → 裸名。
	// 先试限定名让 "Shit::Player" / "MyGame::Player" 能精确区分；
	// 再退裸名让存量 `.scene`（只写 "TransformComponent"）继续可读。
	// MinGW 13.1 unordered_map::find(string_view) 需要显式构造 string。
	const std::string key(name);
	if (auto it = m_nameMap.find(key); it != m_nameMap.end()) return it->second;
	if (auto it = m_shortNameMap.find(key); it != m_shortNameMap.end()) return it->second;
	return nullptr;
}

const TypeInfo* TypeRegistry::getType(std::type_index ti) const {
	auto it = m_typeIndexMap.find(ti);
	return it != m_typeIndexMap.end() ? it->second : nullptr;
}

const TypeInfo* TypeRegistry::getTypeById(uint32_t typeId) const {
	if (typeId == 0) return nullptr;
	auto it = m_idMap.find(typeId);
	return it != m_idMap.end() ? it->second : nullptr;
}

uint32_t TypeRegistry::typeIdOf(std::type_index ti) {
	// 已注册：直接返回注册时分配的稳定 ID
	if (const TypeInfo* registered = getType(ti)) return registered->typeId;

	// 未注册：惰性预分配并记住，注册时沿用（见 registerType 第 3 步）。
	// 这样"反射类型表尚未初始化就先挂组件"（插件早期挂载、单元测试夹具）也不会
	// 把所有组件的键塌成 0。
	auto it = m_orphanTypeIds.find(ti);
	if (it != m_orphanTypeIds.end()) return it->second;

	const uint32_t id = allocateTypeId();
	m_orphanTypeIds.emplace(ti, id);
	return id;
}

void TypeRegistry::forEach(std::function<void(const TypeInfo&)> callback) const {
	for (const auto& info : m_typeStorage) {
		if (info) callback(*info);
	}
}

void TypeRegistry::initBuiltinTypes() {
	auto reg = [this](const char* name, size_t size, std::type_index ti) {
		TypeInfo info;
		info.name      = name;
		info.size      = size;
		info.typeIndex = ti;
		registerType(std::move(info));
	};

	reg("int",                 sizeof(int),                 typeid(int));
	reg("unsigned int",         sizeof(unsigned int),        typeid(unsigned int));
	reg("long",                sizeof(long),                typeid(long));
	reg("unsigned long",        sizeof(unsigned long),       typeid(unsigned long));
	reg("long long",           sizeof(long long),           typeid(long long));
	reg("unsigned long long",   sizeof(unsigned long long),  typeid(unsigned long long));

	reg("float",               sizeof(float),               typeid(float));
	reg("double",              sizeof(double),              typeid(double));
	reg("bool",                sizeof(bool),                typeid(bool));
	reg("char",                sizeof(char),                typeid(char));
	reg("unsigned char",        sizeof(unsigned char),       typeid(unsigned char));

	reg("int8_t",   sizeof(std::int8_t),   typeid(std::int8_t));
	reg("int16_t",  sizeof(std::int16_t),   typeid(std::int16_t));
	reg("int32_t",  sizeof(std::int32_t),   typeid(std::int32_t));
	reg("int64_t",  sizeof(std::int64_t),   typeid(std::int64_t));
	reg("uint8_t",  sizeof(std::uint8_t),   typeid(std::uint8_t));
	reg("uint16_t", sizeof(std::uint16_t),  typeid(std::uint16_t));
	reg("uint32_t", sizeof(std::uint32_t),  typeid(std::uint32_t));
	reg("uint64_t", sizeof(std::uint64_t),  typeid(std::uint64_t));

	reg("std::string", sizeof(std::string), typeid(std::string));
	reg("size_t",      sizeof(std::size_t), typeid(std::size_t));
}

void TypeRegistry::resolveBases() {
	for (const auto& owned : m_typeStorage) {
		if (!owned) continue;
		TypeInfo& info = *owned;
		if (info.baseType || info.baseTypeName.empty()) continue;
		if (auto* resolved = getType(info.baseTypeName)) {
			info.baseType = resolved;
		}
	}
}

void TypeRegistry::setRegistrationSource(std::string_view source) {
	m_currentSource = std::string(source);
}

size_t TypeRegistry::unregisterTypesBySource(std::string_view source) {
	// 先收集匹配来源的类型名（unregisterType 会改动索引，不能边迭代边删）
	std::vector<std::string> names;
	names.reserve(m_typeStorage.size());
	for (const auto& info : m_typeStorage) {
		if (info && info->source == source) {
			names.push_back(info->qualifiedName);
		}
	}
	for (const auto& name : names) {
		unregisterType(name);
	}
	return names.size();
}

bool TypeRegistry::unregisterType(std::string_view name) {
	const std::string key(name);

	// 限定名优先，其次裸名（与 getType 的解析顺序一致）
	TypeInfo* info = nullptr;
	if (auto it = m_nameMap.find(key); it != m_nameMap.end()) {
		info = it->second;
	} else if (auto it = m_shortNameMap.find(key); it != m_shortNameMap.end()) {
		info = it->second;
	}
	if (!info) return false;

	// ── 清除所有指向此类型的基类链接 ────────────────────
	// 这一步仍然必要：unique_ptr 存储保证了**地址**稳定，但对象本身被销毁，
	// 指向它的 baseType 会变成悬垂指针。这里先断链再删。
	for (const auto& owned : m_typeStorage) {
		if (owned && owned->baseType == info) {
			owned->baseType = nullptr;
		}
	}

	// ── 从各索引摘除 ───────────────────────────────────
	if (!info->qualifiedName.empty()) {
		m_nameMap.erase(info->qualifiedName);
	}
	// 裸名索引只在它确实指向本对象时才擦（可能指向同名的另一个类型）
	if (auto shortIt = m_shortNameMap.find(info->name);
		shortIt != m_shortNameMap.end() && shortIt->second == info) {
		m_shortNameMap.erase(shortIt);
	}
	if (info->typeIndex != std::type_index(typeid(nullptr))) {
		if (auto idxIt = m_typeIndexMap.find(info->typeIndex);
			idxIt != m_typeIndexMap.end() && idxIt->second == info) {
			m_typeIndexMap.erase(idxIt);
		}
	}
	if (auto idIt = m_idMap.find(info->typeId);
		idIt != m_idMap.end() && idIt->second == info) {
		m_idMap.erase(idIt);
	}

	// ── 从存储中移除（只销毁这一个元素，其余元素地址与索引全部不变）──
	for (auto si = m_typeStorage.begin(); si != m_typeStorage.end(); ++si) {
		if (si->get() == info) {
			m_typeStorage.erase(si);
			break;
		}
	}

	// ── 重连剩余类型的基类链接 ──────────────────────────
	// 与旧实现的区别：这里**不需要**重建索引、也不会有"其后元素地址全变"的问题，
	// 只需把"基类刚被卸载"的那些类型的 baseType 重新解析（可能解析不到 → 置空）。
	for (const auto& owned : m_typeStorage) {
		if (!owned || owned->baseTypeName.empty()) continue;
		if (owned->baseType) continue;   // 仍然有效，无需重连
		if (auto* resolved = getType(owned->baseTypeName)) {
			owned->baseType = resolved;
		}
	}

	return true;
}

} // namespace Shit
