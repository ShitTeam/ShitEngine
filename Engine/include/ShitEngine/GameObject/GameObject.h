#pragma once
#include <string>
#include <unordered_map>
#include <typeindex>
#include <memory>
#include <utility>

#include "../Core/Config.h"
#include "../Component/Component.h"
#include "../Component/Behavior.h"
#include "../Component/RendererComponent.h"
#include "../Reflection/TypeRegistry.h"
#include "../Scene/Scene.h"

namespace Shit {
	class Scene; // 前向声明
	template <typename T> class WeakComponentRef;  // 前向声明（组件弱引用，见文件末尾定义）

	/// @brief 分配下一个 GameObject 持久 ID（单调递增，**永不复用**，从 1 起，0 保留为"无效"）
	///
	/// 与 `GenerateComponentUuid()` 的分工：组件用 64 位随机 UUID（跨进程/跨存档
	/// 也需要唯一，随机更合适）；对象用**单调计数器**，因为对象身份只在进程内
	/// 有意义，而单调递增额外给出两个免费的好处——①永不复用（见下）②数值顺序
	/// 就是创建顺序，枚举可以直接按它排序。
	///
	/// **为什么必须是"永不复用"而不是"指针当 ID"**：分配器会复用刚释放的地址。
	/// 若用指针当跨语言句柄，一个已销毁对象的旧句柄会在新对象占用同一地址后
	/// **静默**指向新对象——没有任何报错，行为却是错的。这是"静默串身份"的
	/// 典型形态，本项目在 `typeId` / `Component::uuid` 上已经确立同样的原则
	/// （见 `TypeRegistry::allocateTypeId` 的注释）。
	SHIT_API uint64_t GenerateGameObjectUuid();

	/**
	 * @brief 游戏物体类
	 *
	 * 构造函数私有，只能通过 Scene::createGameObject 或 Scene::instantiate 创建。
	 *
	 * ## 硬约束：每类型一组件（已拍板的设计决策）
	 *
	 * **同一个 GameObject 上，每种组件类型至多存在一个实例**，容器键是
	 * 稳定 `typeId`（`unordered_map<typeId, unique_ptr<Component>>`）。
	 * 这对原生组件与托管脚本一视同仁：**一个脚本类也是组件类型**，同一
	 * 对象不能挂两份同类脚本——需要两份就建两个对象，或拆成两个脚本类。
	 * 这是刻意选定的约束，不是"还没实现多实例"的遗留；不要顺手改成多实例。
	 *
	 * 各入口的一致语义（由 `Tests/test_component_uniqueness.cpp` 钉住）：
	 *   - `addComponent<T>()`：已持有同类型时不构造第二个，返回已有实例。
	 *   - `addComponentInstance()`：已持有同类型时**丢弃并销毁传入实例**，
	 *     返回已有实例（已有的字段/生命周期不受影响）。
	 *   - `getComponent<T>()`：每个键只有一个答案，没有"第 N 个"重载。
	 *   - `.scene` / `.prefab`：同类型重复条目在载入时**合并到已有实例**
	 *     （后一条目的字段覆盖前一条），不会产生第二个实例。
	 *   - C# `GameObject.AddComponent<T>()`：走 C ABI，同样返回已有实例；
	 *     SDK 不提供多实例开关。
	 *   - 编辑器「Add Component」菜单：已持有的类型置灰并标「（已有）」。
	 *
	 * 若将来真要支持同类多实例，改的不是某一处 if：容器键（typeId + 实例
	 * 序号）、`getComponent` 家族、C ABI、检查器菜单与 `.scene` 格式都要动。
	 * 决策记录见 `ARCHITECTURE_ROADMAP.md` §5「D6 · 每类型一组件」。
	 */
	class SHIT_API GameObject final {
		friend class Scene;
	private:
		GameObject(const std::string& name);

	public:
		~GameObject() = default;

		// 禁止拷贝和移动
		GameObject(const GameObject&) = delete;
		GameObject& operator=(const GameObject&) = delete;
		GameObject(GameObject&&) = delete;
		GameObject& operator=(GameObject&&) = delete;

		void destroy(); ///< 标记为待销毁（帧末由 Scene 统一清理）；级联标记所有子物体

		// --- 父子关系 ---
		/**
		 * @brief 设置父物体
		 *
		 * 自动从旧父物体的子列表中移除自己，并加入新父物体的子列表。
		 * 传入 nullptr 即解除当前父子关系。跨 Scene 的父子关系将被拒绝并记 WARN。
		 * @param parent 新父物体（可为 nullptr）
		 */
		void setParent(GameObject* parent);

		GameObject* getParent() const { return m_parent; }                        ///< 获取父物体
		const std::vector<GameObject*>& getChildren() const { return m_children; } ///< 获取子物体列表
		/// @brief 添加子物体（等价于 child->setParent(this)）
		void addChild(GameObject* child) { if (child) child->setParent(this); }

		// --- getter & setter ---
		const std::string& getName() const { return m_name; }
		const std::string& getTag() const { return m_tag; }
		Scene* getScene() const { return m_scene; }
		bool isNeedDestroy() const { return m_needDestroy; }

		/// @brief 对象持久 ID（单调分配、**永不复用**；构造时确定，跨对象生命周期不变）
		///
		/// 用途：跨语言的不透明句柄载体（`CApi/ShitApi.h` 的 `ShitGameObject`）。
		/// 为什么不直接用 `GameObject*`：指针会被分配器复用，已销毁对象的旧指针
		/// 会在新对象占用同一地址后静默指向新对象。详见 `GenerateGameObjectUuid`。
		///
		/// **不序列化**：`.scene` 里的对象身份是数组下标（`parent` 字段就用它），
		/// 运行时 ID 每次加载都会重新分配，落盘反而是错的身份。
		uint64_t getUuid() const { return m_uuid; }

		/// 自身启用标志（isActiveInHierarchy 为含父链的最终生效状态）
		bool isActive() const { return m_active; }
		/// 层级生效状态：自身与所有祖先都启用（Unity 语义：父失活子随失活）
		bool isActiveInHierarchy() const {
			if (!m_active) return false;
			for (const GameObject* p = m_parent; p; p = p->m_parent)
				if (!p->m_active) return false;
			return true;
		}
		void setActive(bool active) {
			if (active == m_active) return;
			m_active = active;   // 渲染/行为/UI/物理按 isActiveInHierarchy 过滤
			if (m_scene) m_scene->bumpGeneration();
		}

		void setName(const std::string& name) {
			if (name == m_name) return;
			m_name = name;   // 场景树显示名随结构变更同步（编辑器据此刷新树）
			if (m_scene) m_scene->bumpGeneration();
		}
		void setTag(const std::string& tag) {
			if (tag == m_tag) return;
			m_tag = tag;   // 编辑器属性面板可编辑，改后需联动刷新
			if (m_scene) m_scene->bumpGeneration();
		}
		void setScene(Scene* scene);  ///< 设置所属场景（同时触发未注册组件的 onAttach）
		void setNeedDestroy(bool needDestroy) { m_needDestroy = needDestroy; }

		/**
		 * @brief 获取全部组件（按稳定 typeId 索引）
		 *
		 * Phase 1.2 把键从 `std::type_index` 换成 `uint32_t typeId`：
		 *   - `type_index` 是进程内 RTTI 地址，跨 DLL/跨编译器不稳定，C# 侧更不存在；
		 *   - `typeId` 由 TypeRegistry 单调分配、永不复用，是可序列化的跨语言身份。
		 * 未注册类型也能拿到 ID（惰性分配），因此"反射表未初始化就挂组件"不会塌成同一个桶。
		 */
		std::unordered_map<uint32_t, std::unique_ptr<Component>>& getComponents() { return m_components; }

		/// @brief 只读遍历全部组件（供系统补扫等使用，避免暴露内部可变 map）
		/// 安全遍历：先快照指针再逐回调，且回调前重验组件仍归属本对象——
		/// 回调内 removeComponent 修改 map 不会使迭代器失效，已移除的组件也不会被调用。
		template <typename Fn>
		void forEachComponent(Fn&& fn) {
			std::vector<Component*> snapshot;
			snapshot.reserve(m_components.size());
			for (auto& [type, comp] : m_components) {
				if (comp) snapshot.push_back(comp.get());
			}
			for (Component* comp : snapshot) {
				bool owned = false;
				for (auto& [type, c] : m_components) {
					if (c.get() == comp) { owned = true; break; }
				}
				if (owned) fn(comp);
			}
		}

		/// @brief 创建指向本对象上 T 组件的弱引用（组件被移除/对象销毁后自动失效）
		template <typename T>
		WeakComponentRef<T> getWeakRef() {
			return WeakComponentRef<T>(this, m_lifetime);
		}

		/**
		 * @brief 动态添加组件实例（Prefab 实例化等反射场景用，所有权转移给 GameObject）
		 * @param component 已通过反射工厂创建的组件实例
		 * @return 添加后的组件指针（若已存在同类型，则**丢弃并销毁传入实例**、
		 *         返回已有的——传入实例的 onCreate/onAttach 不会被调用）
		 *
		 * 约束：每个 GameObject 每种组件类型至多一个实例（见类注释）。
		 */
		Component* addComponentInstance(Component* component);

		/**
		 * @brief 添加组件
		 * @tparam T 组件类型（须继承 Component）
		 * @tparam Args 构造参数类型
		 * @param args 传递给组件构造函数
		 * @return 组件指针（若已存在同类型则**不构造第二个**，直接返回已有实例；
		 *         `args` 被忽略）
		 *
		 * 约束：每个 GameObject 每种组件类型至多一个实例（见类注释）。
		 */
		template <typename T, typename... Args>
		T* addComponent(Args&&... args) {
			static_assert(std::is_base_of_v<Component, T>, "添加的组件必须继承自 Component！");

			const uint32_t typeId = TypeRegistry::TypeIdOf<T>();

			if (hasComponent<T>()) { // 是否已经存在
				return getComponent<T>();
			}

			// 创建组件
			auto new_component = std::make_unique<T>(std::forward<Args>(args)...);
			T* new_component_ptr = new_component.get();
			new_component->setOwner(this);
			new_component->setTypeId(typeId);

			// 先插入容器，再触发生命周期回调。若 onAttach/onCreate 内销毁了 owner
			//（如 removeGameObject 立即清理），对已释放对象写 map 会堆破坏；先入表则
			// 回调内可以安全地把自己移除，clean() 也能遍历到它。
			m_components[typeId] = std::unique_ptr<Component>(new_component.release());
			if (m_scene) m_scene->bumpGeneration();   // 组件结构变更：通知场景代数递增

			// 捕获回调可能用到的数据：回调内可能销毁 owner（this），之后不能再触碰 this
			Scene* scene = m_scene;
			std::weak_ptr<void> lifetime = m_lifetime;
			const std::string goName = m_name;

new_component_ptr->onCreate(); // onCreate：轻量初始化
				if (lifetime.expired()) return nullptr;   // 回调销毁了 owner → 组件已随 clean() 释放

				// onCreate 回调可能 removeComponent 移除了本组件（owner 存活时 lifetime 检查不生效），
				// 先确认组件仍归属本对象，再 isRegistered/onAttach，避免解引用已析构实例
				{
					auto it = m_components.find(typeId);
					if (it == m_components.end() || it->second.get() != new_component_ptr) return nullptr;
				}

				// 若已挂载场景则立即执行 onAttach（注册到 System）。
			// 注册状态由组件自身的 onAttach 维护（基类默认置 true），此处不强制置位，
			// 以便"组件先加、驱动系统后注册"时能被 System::init 补挂。
			if (scene && !new_component_ptr->isRegistered()) {
				new_component_ptr->onAttach();
			}
			if (lifetime.expired()) return nullptr;   // onAttach 销毁了 owner

			// P20: 组件 UUID 入场景索引（引用字段寻址；幂等，与 setScene 全量 sweep 兼容）
			// 防御：onCreate/onAttach 回调可能已 removeComponent 移除并析构本组件
			//（owner 未销毁时 lifetime 检查不生效），先确认组件仍归属本对象再索引。
			if (scene) {
				auto it = m_components.find(typeId);
				if (it != m_components.end() && it->second.get() == new_component_ptr) {
					scene->indexComponentUuid(new_component_ptr);
				}
			}

			ST_CORE_TRACE("GameObject : {} 已添加 组件 {}", goName, typeid(T).name());

			return new_component_ptr;
		}

		/**
		 * @brief 获取组件
		 * @tparam T 组件类型
		 * @return 组件裸指针
		 *
		 * 每个类型至多一个实例，因此没有"取第 N 个"的重载（见类注释）。
		 */
		template <typename T>
		T* getComponent() {
			static_assert(std::is_base_of_v<Component, T>, "获取的组件必须继承自 Component！");
			const uint32_t typeId = TypeRegistry::TypeIdOf<T>();

			if (auto it = m_components.find(typeId); it != m_components.end()) {
				return static_cast<T*>(it->second.get());
			}
			return nullptr;
		}

		/**
		 * @brief 检查是否存在某个组件
		 * @tparam T 组件类型
		 * @return 是否存在组件
		 */
		template <typename T>
		bool hasComponent() {
			static_assert(std::is_base_of_v<Component, T>, "检查的组件必须继承自 Component！");

			return m_components.contains(TypeRegistry::TypeIdOf<T>());
		}

		/**
		 * @brief 移除某个组件
		 * @tparam T 组件类型
		 *
		 * 生命周期调用顺序：onDetach → onDestroy
		 */
		template <typename T>
		void removeComponent() {
			static_assert(std::is_base_of_v<Component, T>, "移除的组件必须继承自 Component！");
			removeComponentById(TypeRegistry::TypeIdOf<T>());
		}

		/**
		 * @brief 按稳定类型 ID 移除组件（编辑器/反射场景用，与 removeComponent<T>() 等价）
		 * @param typeId 组件类型 ID（`TypeInfo::typeId` / `TypeRegistry::TypeIdOf<T>()`）
		 */
		void removeComponentById(uint32_t typeId) {
			if (auto it = m_components.find(typeId); it != m_components.end()) {
				// 先从容器取出再调回调，避免回调内再次 removeComponent 造成迭代器失效/重复回调
				auto comp = std::move(it->second);
				m_components.erase(it);
				if (m_scene) m_scene->bumpGeneration();   // 组件结构变更：通知场景代数递增
				// P20: 组件 UUID 出索引（引用字段随即失效；onDetach 内再 unregister 也幂等）
				if (m_scene) m_scene->unindexComponentUuid(comp.get());
				comp->onDetach();
				comp->onDestroy();
			}
		}

		/**
		 * @brief 按 type_index 移除组件（兼容旧调用点；内部转 typeId 查找）
		 * @deprecated 新代码请用 `removeComponentById(TypeInfo::typeId)`
		 */
		void removeComponent(const std::type_index& typeIndex) {
			// 先用 type_index 找到实际持有的组件，再按其自身的 typeId 移除——
			// 不能直接用 TypeIdOf(typeIndex)，因为 type_index → typeId 的映射
			// 在"组件用旧 typeid 挂载、类型后来被重注册"时可能已不同。
			for (auto& [id, comp] : m_components) {
				if (!comp) continue;
				// Phase 3.2：优先按组件自己报告的类型身份比对（托管脚本组件靠
				// `getTypeInfo()->typeIndex` 命中，RTTI 只会给出 ManagedComponent）。
				// `TypeInfo::typeIndex` 对原生类型就是它的 RTTI 索引，因此这条
				// 分支对原生组件的行为与改动前完全一致。
				const TypeInfo* ti = comp->getTypeInfo();
				if (ti && ti->typeIndex == typeIndex) {
					removeComponentById(id);
					return;
				}
				// 兜底：未注册组件（无 TypeInfo）仍按 RTTI 比对
				if (!ti && std::type_index(typeid(*comp)) == typeIndex) {
					removeComponentById(id);
					return;
				}
			}
		}

	private:
		void clean(); // 清理（只能 Scene 调用）
		void removeFromParentChildren(); // 从当前父物体的子列表中移除自己

		std::string m_name; // 游戏物体名称
		std::string m_tag; // 标签
		bool m_active = true; // 是否启用（失活对象不渲染/不更新行为/UI/物理，随父链级联）
		Scene* m_scene = nullptr; // 所在 Scene 指针
		std::unordered_map<uint32_t, std::unique_ptr<Component>> m_components; // 挂载的组件（键 = 稳定 typeId）
		bool m_needDestroy = false; // 是否需要销毁（由 Scene 负责销毁）

		uint64_t m_uuid = 0; ///< 持久 ID（构造时单调分配；见 GenerateGameObjectUuid）

		GameObject* m_parent = nullptr; // 父物体（裸指针，所有权归 Scene）
		std::vector<GameObject*> m_children; // 子物体列表（裸指针，仅表达层级）

		// 生命周期令牌：本对象随 unique_ptr 销毁时，所有持 weak_ptr 的 WeakComponentRef 自动失效，
		// 避免 WeakComponentRef 在 owner 已被销毁后解引用悬垂的 GameObject 指针。
		std::shared_ptr<void> m_lifetime = std::make_shared<int>(0);
	};

	/**
	 * @brief 组件弱引用
	 *
	 * 安全持有组件引用而不导致悬垂：不存组件指针，只存 owner + 生命周期令牌 + 模板类型，
	 * 访问时通过 owner->getComponent<T>() 现查。组件被 removeComponent 移除、或所属
	 * GameObject 被销毁后，get() 返回 nullptr（逻辑已死可检测），不会 use-after-free。
	 *
	 * 用法：
	 *   auto ref = go->getWeakRef<Shit::UIText>();
	 *   button->setOnClick([ref]() {
	 *       if (Shit::UIText* t = ref.get()) t->setText("...");  // 已移除则安全跳过
	 *   });
	 *
	 * 注意：这是"弱引用"不是"强引用"——不能阻止组件销毁，也不延长其生命周期。
	 * 若组件必须长期存活，属于生命周期设计问题而非引用问题。
	 */
	template <typename T>
	class WeakComponentRef {
	public:
		WeakComponentRef() = default;
		explicit WeakComponentRef(GameObject* owner, const std::weak_ptr<void>& lifetime)
			: m_owner(owner), m_lifetime(lifetime) {}

		/// @brief 获取组件（组件已移除或对象已销毁则返回 nullptr）
		T* get() const {
			if (!m_owner || m_lifetime.expired()) return nullptr;
			return m_owner->template getComponent<T>();
		}

		/// @brief 组件当前是否有效（onAttach 后、removeComponent 前，且 owner 未被销毁）
		bool valid() const { return get() != nullptr; }

		/// @brief 便捷解引用（调用前建议先 valid() 检查或直接解引用判空）
		T* operator->() const { return get(); }
		explicit operator bool() const { return valid(); }

		/// @brief 获取所属 GameObject（可能已被销毁，调用方需自行保证安全）
		GameObject* getOwner() const { return m_owner; }

	private:
		GameObject* m_owner = nullptr;
		std::weak_ptr<void> m_lifetime;
	};
}
