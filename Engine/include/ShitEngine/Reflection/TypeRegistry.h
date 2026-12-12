#pragma once

#include "ShitEngine/Reflection/TypeInfo.h"
#include "ShitEngine/Core/Core.h"

#include <string_view>
#include <functional>
#include <memory>
#include <vector>
#include <unordered_map>
#include <string>

// ── P1-3: 类型名 demangle 依赖 ──────────────────────
#if defined(__GNUC__) || defined(__clang__)
#if __has_include(<cxxabi.h>)
#include <cxxabi.h>
#define SHIT_HAS_CXXABI 1
#endif
#endif

namespace Shit {

class TypeInfoBuilder;

class SHIT_API TypeRegistry {
public:
	void registerType(TypeInfo info);
	void initBuiltinTypes();
	void resolveBases();                ///< 解析所有未解析的基类引用（消除 SIOF）
	bool unregisterType(std::string_view name);  ///< 按名称卸载类型
	/// @brief 设置后续注册类型的来源标记（空 = 引擎内置，插件注册前设为插件名）
	void setRegistrationSource(std::string_view source);
	/// @brief 卸载指定来源注册的全部类型（插件卸载前调用，防止 factory 悬垂）
	size_t unregisterTypesBySource(std::string_view source);

	[[nodiscard]] const TypeInfo* getType(std::string_view name) const;

	/// @brief 按 type_index 查询（Prefab 动态克隆等场景用）
	[[nodiscard]] const TypeInfo* getType(std::type_index ti) const;

	/// @brief 按稳定 ID 查询（跨语言身份通道；C# 侧只认这个）
	[[nodiscard]] const TypeInfo* getTypeById(uint32_t typeId) const;

	/**
	 * @brief 取某个 type_index 的稳定 ID，**未注册时惰性分配**
	 *
	 * 为什么不直接 `Get<T>()->typeId`：组件可以在反射类型注册之前被挂载
	 * （插件注册时序、编辑器早期初始化、单元测试夹具）。若那时返回 0，
	 * `GameObject` 的组件键就会塌成一个桶。这里为未注册类型预先分配 ID
	 * 并记在 `m_orphanTypeIds` 里，后续真正注册时**沿用该 ID**（见 registerType），
	 * 于是"注册前挂的组件"与"注册后挂的组件"身份一致。
	 */
	[[nodiscard]] uint32_t typeIdOf(std::type_index ti);

	template<typename T>
	[[nodiscard]] uint32_t typeIdOf() { return typeIdOf(std::type_index(typeid(T))); }

	template<typename T>
	[[nodiscard]] const TypeInfo* getType() const {
		auto it = m_typeIndexMap.find(std::type_index(typeid(T)));
		return it != m_typeIndexMap.end() ? it->second : nullptr;
	}

	/// @brief 模板类型的稳定 ID（已注册返回注册 ID，未注册则惰性分配；永不为 0）
	template<typename T>
	[[nodiscard]] uint32_t getTypeId() { return typeIdOf<T>(); }

	void forEach(std::function<void(const TypeInfo&)> callback) const;
	[[nodiscard]] size_t count() const { return m_typeStorage.size(); }

	// ── 静态门面 ──

	static TypeRegistry& GetInstance();

	static void Register(TypeInfo info) { GetInstance().registerType(std::move(info)); }
	static void InitBuiltinTypes() { GetInstance().initBuiltinTypes(); }
	static void ResolveBases() { GetInstance().resolveBases(); }
	static bool UnregisterType(std::string_view name) { return GetInstance().unregisterType(name); }
	static void SetRegistrationSource(std::string_view source) { GetInstance().setRegistrationSource(source); }
	static size_t UnregisterTypesBySource(std::string_view source) { return GetInstance().unregisterTypesBySource(source); }
	static const TypeInfo* Get(std::string_view name) { return GetInstance().getType(name); }
	static const TypeInfo* Get(std::type_index ti) { return GetInstance().getType(ti); }
	static const TypeInfo* GetById(uint32_t typeId) { return GetInstance().getTypeById(typeId); }

	template<typename T>
	static const TypeInfo* Get() { return GetInstance().getType<T>(); }

	/// @brief 模板类型的稳定 ID（便捷入口；未注册则惰性分配，永不为 0）
	template<typename T>
	static uint32_t TypeIdOf() { return GetInstance().typeIdOf<T>(); }

	/// @brief 按 type_index 取稳定 ID（未注册则惰性分配；供非模板调用点使用）
	static uint32_t TypeIdOf(std::type_index ti) { return GetInstance().typeIdOf(ti); }

	static void ForEach(std::function<void(const TypeInfo&)> callback) { GetInstance().forEach(std::move(callback)); }
	static size_t Count() { return GetInstance().count(); }

	TypeRegistry(const TypeRegistry&) = delete;
	TypeRegistry& operator=(const TypeRegistry&) = delete;
	TypeRegistry(TypeRegistry&&) = delete;
	TypeRegistry& operator=(TypeRegistry&&) = delete;

private:
	friend class EngineContext;
	TypeRegistry() = default;
	~TypeRegistry() = default;

	friend class TypeInfoBuilder;

	/// @brief 分配一个永不复用的稳定类型 ID（从 1 起；0 保留为"无效"）
	uint32_t allocateTypeId();

	/// @brief 从 qualifiedName 推导裸名（去命名空间前缀）
	static std::string deriveShortName(std::string_view qualifiedName);

	// 存储用 unique_ptr：TypeInfo 地址**永久稳定**（vector 扩容只移动指针，不移动对象）。
	// 这是 Phase 1.3 的核心——此前用 deque<TypeInfo>，中段 erase 会让其后所有元素的
	// 地址改变，unregisterType 必须重建全部索引并重连 baseType 指针（TypeRegistry.cpp
	// 旧实现有整整 40 行在打这个补丁），而任何下游缓存的 TypeInfo* 仍会悬垂。
	// 换成 unique_ptr 后：删除元素只销毁它自己，其余元素的地址与索引全部不受影响。
	std::vector<std::unique_ptr<TypeInfo>>                          m_typeStorage;
	std::unordered_map<std::string, TypeInfo*>                      m_nameMap;        ///< 键 = qualifiedName（无命名空间时等于裸名）
	std::unordered_map<std::string, TypeInfo*>                      m_shortNameMap;   ///< 键 = 裸名（.scene 兼容；同名时保留首个）
	std::unordered_map<uint32_t, TypeInfo*>                         m_idMap;          ///< 键 = 稳定 typeId
	std::unordered_map<std::type_index, const TypeInfo*>            m_typeIndexMap;
	/// 尚未注册就先被问到 ID 的 type_index（惰性预分配）。注册时沿用此 ID，
	/// 保证"注册前挂载的组件"与"注册后挂载的组件"拿到同一个键。
	std::unordered_map<std::type_index, uint32_t>                   m_orphanTypeIds;
	/// qualifiedName → typeId 的**永久**账本：unregisterType 不清除，
	/// 于是插件卸载再加载（热重载）时同名类型能拿回原 ID，已加载场景的组件身份不失效。
	std::unordered_map<std::string, uint32_t>                       m_stableIdsByName;
	std::string                                                     m_currentSource;  ///< 当前注册来源标记
	uint32_t                                                        m_nextTypeId = 1; ///< 单调递增分配器（0 保留）
};

// ── P1-3: 类型名 demangle ────────────────────────────
// GCC/MinGW: abi::__cxa_demangle, MSVC: typeid 直接可读
inline std::string DemangleTypeName(const char* mangled) {
#if defined(SHIT_HAS_CXXABI)
	int status = 0;
	char* demangled = abi::__cxa_demangle(mangled, nullptr, nullptr, &status);
	if (status == 0 && demangled) {
		std::string result(demangled);
		::free(demangled);
		return result;
	}
#endif
	// MSVC 或 demangle 失败：直接返回原名
	return std::string(mangled);
}

/// 计算成员指针相对于类基址的偏移量（供反射注册代码使用）
/// 用法: memberOffset(&MyClass::myField)
/// 需要通过 friend 声明获取 private/protected 成员的访问权
template<typename T, typename M>
inline size_t memberOffset(M T::*member) {
	return reinterpret_cast<size_t>(&(static_cast<T*>(nullptr)->*member));
}

class SHIT_API TypeInfoBuilder {
public:
	TypeInfoBuilder& Base(const TypeInfo* baseType) {
		m_info.baseType = baseType;
		return *this;
	}

	/// @brief 按名称指定基类（延迟解析，消除 SIOF）
	/// Register() 时尝试解析，ResolveBases() 时再次尝试
	TypeInfoBuilder& Base(const char* name) {
		m_info.baseTypeName = name ? name : "";
		return *this;
	}

	template<typename T>
	TypeInfoBuilder& Base() {
		m_info.baseType = TypeRegistry::Get<T>();
		return *this;
	}

	// 原始 Field 注册（offset + size）
	// Phase 1.4：没有成员指针时按「类型名 + 实际字节数」推导 kind 并安装裸内存访问器。
	// 这一路只服务无 SHIT_REFLECT_BODY 授权的类型（插件/旧代码），宽度守卫在
	// MakeRawFieldAccessors 里——不符就降级为不可编解码，绝不按猜的宽度读写。
	TypeInfoBuilder& Field(const char* name, size_t offset, size_t size, const char* typeName) {
		m_info.fields.push_back({name, offset, size, typeName});
		FieldInfo& f = m_info.fields.back();
		f.kind = FieldKindFromTypeName(f.typeName, f.size);
		auto [r, w] = MakeRawFieldAccessors(f.offset, f.size, f.kind);
		f.read  = std::move(r);
		f.write = std::move(w);
		return *this;
	}

	// ── P1-3: 成员指针重载（自动推导 offset + size + typeName）──
	template<typename T, typename M>
	TypeInfoBuilder& Field(const char* name, M T::*member) {
		m_info.fields.push_back({
			name,
			memberOffset(member),
			sizeof(M),
			DemangleTypeName(typeid(M).name())
		});
		installMemberAccessors<T, M>(m_info.fields.back(), member);
		return *this;
	}

	template<typename T, typename M>
	TypeInfoBuilder& Field(const char* name, M T::*member, const char* typeName) {
		m_info.fields.push_back({
			name,
			memberOffset(member),
			sizeof(M),
			typeName
		});
		installMemberAccessors<T, M>(m_info.fields.back(), member);
		return *this;
	}

	// ── P2: 字段元数据（编辑器属性显示用）───────────
	TypeInfoBuilder& Meta(const FieldMeta& meta) {
		if (!m_info.fields.empty()) {
			m_info.fields.back().meta.push_back(meta);
		}
		return *this;
	}

	// ── P20: 组件引用字段标记（ComponentRef<T>，编辑器拖拽引用 + UUID 序列化）──
	// 由扫描器为 ComponentRef<...> 字段自动生成；普通字段不调用。
	TypeInfoBuilder& Ref(const char* refType) {
		if (!m_info.fields.empty() && refType) {
			m_info.fields.back().refType = refType;
		}
		return *this;
	}

	// ── P3: 枚举常量 ──────────────────────────────────
	TypeInfoBuilder& Value(const char* name, int64_t val) {
		m_info.enumValues.push_back({name, val});
		return *this;
	}

		// ── 方法注册 ──────────────────────────────────────
		TypeInfoBuilder& Method(const char* name, const char* returnType,
			std::function<void*(void*, const void**)> invoker,
			std::vector<std::string> paramTypes = {}) {
			MethodInfo mi;
			mi.name = name;
			mi.returnType = returnType ? returnType : "void";
			mi.paramTypes = std::move(paramTypes);
			mi.invoker = std::move(invoker);
			m_info.methods.push_back(std::move(mi));
			return *this;
		}

	TypeInfoBuilder& MethodMeta(const FieldMeta& meta) {
		if (!m_info.methods.empty()) {
			m_info.methods.back().meta.push_back(meta);
		}
		return *this;
	}

	// ── 属性注册（getter/setter 对）──────────────────
	TypeInfoBuilder& Property(const char* name, const char* typeName,
		std::function<void*(void*)> getter,
		std::function<void(void*, const void*)> setter) {
		PropertyInfo pi;
		pi.name = name;
		pi.typeName = typeName ? typeName : "";
		pi.getter = std::move(getter);
		pi.setter = std::move(setter);
		// Phase 1.4：属性也带 kind，于是 Prefab 的 propertyToJson/propertyFromJson
		// 第二份白名单可以删除，属性与字段共用 FieldValue 通道。
		// 注意属性**没有 size**（值在 getter 的线程局部槽位里，宽度由类型名唯一确定），
		// 因此不能用 FieldKindFromTypeName 的"4 字节未知类型当枚举"兜底——
		// 那会把一个拼错的属性类型名当成 int32 去写，正是 S3 那类事故。
		pi.kind = PropertyKindFromTypeName(pi.typeName);
		m_info.properties.push_back(std::move(pi));
		return *this;
	}

	TypeInfoBuilder& PropertyMeta(const FieldMeta& meta) {
		if (!m_info.properties.empty()) {
			m_info.properties.back().meta.push_back(meta);
		}
		return *this;
	}

	// ── Phase 3.2：托管字段（脚本宿主注册用）─────────────────────────
	//
	// 托管字段的值**不在** C++ 对象内存里（在 CLR 堆上，由 GCHandle 持有），
	// 因此：
	//   ① offset / size 无意义，这里固定填 0；
	//   ② 访问器必须由调用方（脚本宿主）提供，不能用成员指针推导。
	//
	// 为什么做成 builder 方法而不是让宿主自己 push_back 到 `m_info.fields`：
	// `m_info` 是 private。开放一个"填好整个 FieldInfo 再交给我"的入口，
	// 比把仓储结构暴露出去安全得多 —— 后者会让宿主能塞进任何东西（包括
	// 让 `elementKind` 与 `kind` 自相矛盾的组合，那种矛盾在序列化时才爆）。
	//
	// 与 `Field(name, offset, size, typeName)` 的分工：那一路是**无成员指针的
	// 原生类型**（插件/旧代码），会尝试用 `MakeRawFieldAccessors` 生成
	// 裸内存访问器；托管字段绝对不能走那条（对 CLR 堆上的对象做 memcpy
	// 是双重释放级的错误）。所以这里显式要求调用方给访问器。
	TypeInfoBuilder& ManagedField(const char* name,
	                              FieldKind kind,
	                              FieldReadFn read,
	                              FieldWriteFn write,
	                              const char* typeName = nullptr) {
		FieldInfo info;
		info.name     = name ? name : "";
		info.offset   = 0;
		info.size     = 0;
		info.typeName = typeName ? typeName : "";
		info.kind     = kind;
		info.read     = std::move(read);
		info.write    = std::move(write);
		m_info.fields.push_back(std::move(info));
		return *this;
	}

	/// @brief 取**刚追加**的那个字段（用于逐个补充 kind / 元素描述符 / 元数据）
	///
	/// 返回引用而不是指针：调用方紧接着就要写它，而"这个引用必定指向
	/// `m_info.fields` 的最后一个元素"是它的全部契约。调用方负责不要在
	/// 追加下一个字段后再使用它（那会让引用指向别的元素）。
	FieldInfo& LastField() {
		// 空表时返回一个静态兜底而不是 UB：调用方写错顺序（没先调
		// ManagedField 就取 LastField）不该是未定义行为，那种错应该表现为
		// "字段没生效"，而不是崩溃。
		static FieldInfo kBootstrapSink;
		if (m_info.fields.empty()) {
			kBootstrapSink = FieldInfo{};
			return kBootstrapSink;
		}
		return m_info.fields.back();
	}

	/// @brief 取**刚追加**的那个属性（同上）
	PropertyInfo& LastProperty() {
		static PropertyInfo kBootstrapSink;
		if (m_info.properties.empty()) {
			kBootstrapSink = PropertyInfo{};
			return kBootstrapSink;
		}
		return m_info.properties.back();
	}

	/// @brief 结束链式调用并交出 `TypeInfo`（托管类型注册用，走 `Register` 之外的路）
	///
	/// 与 `Register<T>()` 的区别：那条路要求有一个 C++ 模板类型 `T`（用来填
	/// `typeIndex`）。托管类型**没有** C++ 类型，`typeIndex` 保持
	/// `typeid(nullptr)`——见 `ScriptBridge` 的说明（填假值会诱使
	/// `TypeRegistry::Get(type_index)` 命中它）。
	TypeInfo Finish() { return std::move(m_info); }

	// ── P1-2: 工厂注册 ─────────────────────────────────
	template<typename T>
	TypeInfoBuilder& Factory() {
		m_info.factory = makeFactory<T>(std::is_abstract<T>{});
		return *this;
	}

	/// @brief 指定命名空间限定名（"Shit::Player"）；不调用则由 name 推导
	TypeInfoBuilder& Qualified(const char* qualifiedName) {
		if (qualifiedName && *qualifiedName) m_info.qualifiedName = qualifiedName;
		return *this;
	}

	template<typename T>
	void Register() {
		m_info.typeIndex = std::type_index(typeid(T));

		// Phase 1.7：把声明了资产类型的字符串字段提升为 `FieldKind::AssetRef`。
		// 必须在注册前做（而不是在 installMemberAccessors 里），因为后者按 C++ 类型
		// 推导 kind——`std::string` 就是 `String`，元数据在这里才可见。
		// 内联实现而非调用成员函数：成员函数定义在本类 private 区之后，模板
		// `Register<T>` 的实例化点看不到它（C++ 的两阶段查找），会直接报
		// "未找到匹配的重载函数"——一个和逻辑毫无关系的编译错误。
		for (auto& field : m_info.fields) {
			if (field.kind != FieldKind::String) continue;
			bool isAsset = false;
			for (const auto& meta : field.meta) {
				if (meta.assetType != AssetType::None) { isAsset = true; break; }
			}
			if (isAsset) field.kind = FieldKind::AssetRef;
		}

		// 尝试立即解析 baseTypeName（若已注册则直接链接，未注册时留待 ResolveBases 处理）
		if (!m_info.baseType && !m_info.baseTypeName.empty()) {
			auto* resolved = TypeRegistry::Get(m_info.baseTypeName.c_str());
			if (resolved) {
				m_info.baseType = resolved;
			}
		}

		TypeRegistry::Register(std::move(m_info));
	}

private:
	friend TypeInfoBuilder ReflectType(const char* name, size_t size);
	friend TypeInfoBuilder ReflectType(const char* name, size_t size, const char* qualifiedName);

	explicit TypeInfoBuilder(const char* name, size_t size, const char* qualifiedName = nullptr)
		: m_info{} {
		// 逐成员赋值而非聚合初始化：TypeInfo 的字段会随 Phase 1 继续增加，
		// 聚合初始化列表一旦错位就是"静默把 name 塞进 typeId"这类灾难。
		m_info.name          = name ? name : "";
		m_info.size          = size;
		m_info.qualifiedName = qualifiedName ? qualifiedName : "";
		m_info.typeIndex     = std::type_index(typeid(nullptr));
	}

	/// @brief 成员指针路径：编译期推导 kind，并安装直接成员访问器
	/// 为什么访问器由这里生成、而不是让扫描器写进 `.gen.h`：
	///   1. **`.gen.h` 的形态不用变**。生成代码里已经有成员指针
	///      （`&Shit::TransformComponent::m_rotation`），信息完整；把访问器塞进
	///      生成文件会让 30 个已提交的 `.gen.h` 全部重写，插件侧还得重扫。
	///   2. **类型安全在编译期**。`FieldKindOf<M>()` 是模板推导，任何类型拼写
	///      错误在编译期就暴露；若由扫描器写字符串再由运行时解释，错的是运行时。
	///   3. 托管字段走**另一条路**（脚本宿主自己填 `read`/`write`），
	///      两条路在 `FieldInfo` 上汇合，下游看不出差别。
	///
	/// 访问器直接对成员指针解引用，**不经过 `memberOffset()`**：后者那个
	/// `&(T*)nullptr->*member` 技巧在含虚基类的类型上按标准是 UB，这里没必要赌。
	template<typename T, typename M>
	static void installMemberAccessors(FieldInfo& field, M T::*member) {
		field.kind = FieldKindOf<M>();

		// ── Phase 1.6：容器字段 ──
		// 容器必须走专用访问器（真构造/真赋值），不能用裸内存 memcpy。
		// 这里同时填元素描述符，因为只有编译期才知道 `T` 是什么。
		if constexpr (IsStdVector<std::remove_cv_t<M>>::value) {
			using Vec = std::remove_cv_t<M>;
			using E   = typename StdVectorElement<Vec>::type;
			using EU  = std::remove_cv_t<std::remove_reference_t<E>>;

			if constexpr (FieldKindOf<M>() != FieldKind::Container) {
				// 元素不可编解码（不透明类型）：不安装访问器，字段降级为不可编解码
				(void)field;
				(void)member;
			}
			else if constexpr (IsReflected<EU>) {
				// 元素是反射聚合体：值里用 `Struct` 表示，成员集合在**读取时**
				// 从 TypeRegistry 查（不能在注册期缓存 TypeInfo*——类型表会因
				// 热重载就地更新，缓存指针会指向旧数据）。
				field.elementKind = FieldKind::Struct;
				// 存**裸类型名**（与 TypeRegistry 注册键一致，且跨编译器稳定）：
				// MSVC 的 typeid().name() 形如 "struct Shit::AnimatorState"，
				// 直接存会让下游查找失败。
				field.elementTypeName = StripNs(DemangleTypeName(typeid(EU).name()));
				SetReflectedElementAccessors<T, M, EU>(field, member);
			}
			else {
				field.elementKind = FieldKindOf<E>();
				SetScalarElementAccessors<T, M>(field, member);
			}
		}
		else if constexpr (FieldKindOf<M>() == FieldKind::Unknown) {
			// 不透明类型（SDL_FRect / Sprite / GameObject* / 嵌套容器）：
			// 不安装访问器，行为与 Phase 1.4 之前完全一致——不可编解码。
			(void)field;
			(void)member;
		}
		else {
			field.read = [member](const void* obj) -> FieldValue {
				if (!obj) return FieldValue{};
				const auto* self = static_cast<const T*>(obj);
				return FieldValueFromNative(self->*member);
			};
			field.write = [member](void* obj, const FieldValue& value) -> bool {
				if (!obj) return false;
				auto* self = static_cast<T*>(obj);
				return FieldValueToNative(value, self->*member);
			};
		}
	}

	/// @brief 标量元素容器的访问器（`vector<int>` / `vector<string>` …）
	template<typename T, typename M>
	static void SetScalarElementAccessors(FieldInfo& field, M T::*member) {
		field.read = [member](const void* obj) -> FieldValue {
			if (!obj) return FieldValue{};
			const auto* self = static_cast<const T*>(obj);
			return ContainerFromNative(self->*member);
		};
		field.write = [member](void* obj, const FieldValue& value) -> bool {
			if (!obj) return false;
			if (value.kind != FieldKind::Container) return false;
			auto* self = static_cast<T*>(obj);
			return ContainerToNative(value, self->*member);
		};
	}

	/// @brief 反射聚合体元素容器的访问器（`vector<AnimatorState>` …）
	///
	/// 每个元素转成 `FieldValue::Struct`，成员集合由 `EU` 的 `TypeInfo` 决定。
	/// 关键点：`TypeInfo` 在**每次读写时**按名查找，而不是在注册时缓存指针——
	/// 类型表在热重载时会就地更新 `TypeInfo` 内容，缓存指针会指向旧数据。
	template<typename T, typename M, typename EU>
	static void SetReflectedElementAccessors(FieldInfo& field, M T::*member) {
		const std::string shortName = StripNs(DemangleTypeName(typeid(EU).name()));

		field.read = [member, shortName](const void* obj) -> FieldValue {
			if (!obj) return FieldValue{};
			const auto* self = static_cast<const T*>(obj);
			const TypeInfo* eti = TypeRegistry::Get(shortName);
			if (!eti) return FieldValue{};

			std::vector<FieldValue> items;
			items.reserve((self->*member).size());
			for (const auto& elem : self->*member) {
				std::vector<StructField> members;
				members.reserve(eti->fields.size());
				for (const auto& f : eti->fields) {
					StructField sf;
					sf.name  = f.name;
					sf.value = f.ReadValue(&elem);
					members.push_back(std::move(sf));
				}
				items.push_back(FieldValue::MakeStruct(std::move(members)));
			}
			return FieldValue::MakeContainer(std::move(items));
		};

		field.write = [member, shortName](void* obj, const FieldValue& value) -> bool {
			if (!obj) return false;
			if (value.kind != FieldKind::Container) return false;
			const TypeInfo* eti = TypeRegistry::Get(shortName);
			if (!eti) return false;

			auto* self = static_cast<T*>(obj);

			// 先在临时容器里构造全部元素，全部成功才整体提交——避免
			// "前一半新值 + 后一半旧值"的混合状态（调用方看到 false 会以为没变）。
			M tmp;
			tmp.reserve(value.elements.size());
			for (const auto& item : value.elements) {
				if (item.kind != FieldKind::Struct) return false;
				EU elem{};
				for (const auto& sf : item.members) {
					for (const auto& f : eti->fields) {
						if (f.name != sf.name) continue;
						// 单字段失败不阻断：旧存档缺字段/多字段是常态
						f.WriteValue(&elem, sf.value);
						break;
					}
				}
				tmp.push_back(std::move(elem));
			}
			self->*member = std::move(tmp);
			return true;
		};
	}

	/// @brief 去掉类型名的命名空间前缀与编译器装饰（转为引擎注册用的裸类型名）
	///
	/// 两个编译器给的 `typeid(T).name()` 形状不同：
	///   MinGW: `Shit::AnimatorState`（demangle 后）
	///   MSVC:  `struct Shit::AnimatorState`（**带 `struct` 前缀**）
	/// 只剥 `Shit::` 会让 MSVC 下查不到类型表 → 容器元素被当成未知类型、
	/// 聚合元素读出来是空对象（不崩溃、不报错，数据静默丢失）。
	/// 因此这里同时剥掉 MSVC 的 `struct` / `class` / `enum` 前缀。
	static std::string StripNs(std::string_view name) {
		std::string_view s = name;
		// 剥编译器装饰前缀（可能有多个，如 "struct Shit::X"）
		for (;;) {
			if (s.rfind("struct ", 0) == 0)      { s.remove_prefix(7); continue; }
			if (s.rfind("class ", 0) == 0)       { s.remove_prefix(6); continue; }
			if (s.rfind("enum ", 0) == 0)        { s.remove_prefix(5); continue; }
			if (s.rfind("Shit::", 0) == 0)       { s.remove_prefix(6); continue; }
			break;
		}
		return std::string(s);
	}

	// ── Factory SFINAE 辅助：抽象类型跳过 factory ──
	template<typename T>
	static std::function<void*(void*)> makeFactory(std::false_type /* not abstract */) {
		return [](void* mem) -> void* {
			if (mem) return ::new(mem) T();
			return new T();
		};
	}

	template<typename T>
	static std::function<void*(void*)> makeFactory(std::true_type /* abstract */) {
		return nullptr;
	}

	TypeInfo m_info;
};

inline TypeInfoBuilder ReflectType(const char* name, size_t size) {
	return TypeInfoBuilder(name, size);
}

/// @brief 带命名空间限定名的反射入口（推荐；解决跨命名空间同名类型冲突）
/// 生成的 .gen.h 应使用此重载：`ReflectType("Player", sizeof(Player), "MyGame::Player")`
inline TypeInfoBuilder ReflectType(const char* name, size_t size, const char* qualifiedName) {
	return TypeInfoBuilder(name, size, qualifiedName);
}

} // namespace Shit
