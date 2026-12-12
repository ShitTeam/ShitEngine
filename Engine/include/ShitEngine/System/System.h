#pragma once
#include "ShitEngine/Core/Core.h"
#include "ShitEngine/Reflection/Macros.h"
#include <cstdint>


namespace Shit {
    class Scene;
    class Component;
    /**
     * @brief System 基类
     *
     * 所有自定义系统必须继承此类并实现 update() 与 destroy()。
     * 系统按 priority 值排序，小值先执行。
     * 通过 Scene::registerSystem<T>() 注册到场景。
     *
     * WhiteList 模式：无启用字段，仅提供反射基类链锚点
     *（子类可 SHIT_REFLECT 暴露字段，使编辑器可编辑系统属性）。
     */
    class SHIT_API SHIT_REFLECT(WhiteList) System {
        SHIT_REFLECT_BODY(System)
        friend class Scene;   ///< registerSystem 时写入稳定 typeId
    public:
        System(int priority = 0);
        virtual ~System();

        virtual void init();        ///< 初始化（可覆写）
        virtual void update() = 0;    ///< 每帧更新（纯虚）

        /// 固定步长驱动（默认空实现，按需覆写）：由 Scene 在固定步循环内按优先级顺序调用，
        /// 一个渲染帧可能执行 0~N 次（默认 60Hz，见 Scene::FIXED_TIME_STEP）。
        /// 与物理同拍/需要稳定帧率的逻辑（施力、设速度、计时器）放这里，而不是 update()。
        virtual void fixedUpdate(float /*fixedDt*/) { }
        virtual void destroy() = 0;   ///< 销毁（纯虚）

        /// @brief 反射字段被编辑器直写后回调（供子系统把字段变更实时同步到运行时状态）
        virtual void onFieldChanged(const std::string& fieldName) { (void)fieldName; }

        // --- 组件生命周期回调（解耦：组件不再查具体系统类型，由 Scene 广播给所有系统） ---
        /// @brief 组件挂载时调用。返回 true 表示本系统认领并处理了该组件（组件据此确定已注册）。
        virtual bool onComponentAttached(Component* component) { (void)component; return false; }
        /// @brief 组件卸下时调用。
        virtual void onComponentDetached(Component* component) { (void)component; }

        // --- getter & setter ---
        Scene* getScene() const { return m_scene; }
        void setScene(Scene* scene) { m_scene = scene; }

        int getPriority() const { return m_priority; }
        void setPriority(int priority) { m_priority = priority; }

        /// @brief 系统的稳定类型 ID（Phase 1.2；由 Scene::registerSystem 写入）
        uint32_t getTypeId() const { return m_typeId; }

    private:
        /// @brief 由 Scene 注册系统时写入（跨语言身份，与 Component::getTypeId 同源）
        void setTypeId(uint32_t typeId) { m_typeId = typeId; }

    protected:
        SHIT_META(Disable)
        int m_priority;          ///< 优先级（小值先执行）
        SHIT_META(Disable)
        Scene* m_scene = nullptr; ///< 所属场景
        SHIT_META(Disable)
        uint32_t m_typeId = 0;   ///< 稳定类型 ID（见 TypeRegistry::TypeIdOf）

        /// @brief 内部：把认领过的组件标记为未注册（系统销毁/注销时调用）。
        /// 否则组件 m_isRegistered 残留 true，同类系统重新注册时 System::init 补扫会跳过它们，
        /// 导致组件永久失去驱动系统。
        void resetComponent(Component* comp);
    };
}
