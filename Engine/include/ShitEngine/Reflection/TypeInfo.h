#pragma once

#include "ShitEngine/Reflection/FieldKind.h"

#include <string>
#include <vector>
#include <typeindex>
#include <functional>
#include <cstring>
#include <utility>

namespace Shit {

/// 字段元数据（由 SHIT_META 生成，供编辑器属性面板用）
struct RangeMeta {
    float min = 0.0f;
    float max = 0.0f;
};

struct FieldMeta {
    std::string displayName;      ///< 属性面板显示名（空 = 用字段名）
    std::string tooltip;          ///< 悬停提示
    RangeMeta   range;            ///< 数值范围（min==max 表示不限制）
    float       step = 0.0f;      ///< 步长（0 表示默认）
    std::string category;         ///< 属性分组
    bool        readOnly = false; ///< 编辑器是否只读
    bool        serializeAlways = false; ///< 只读但仍序列化（序列化载体字段用——readOnly 语义是"编辑器显示"，不应决定是否落盘）
    std::string unit;             ///< 显示单位（如 "px"、"m/s"）
    /// @brief 资产类型（Phase 1.7；`None` = 普通字符串字段）
    ///
    /// 显式声明「这个 `std::string` 字段指向什么资产」，取代此前检查器靠字段名
    /// 关键字**猜**（`pathSpecForFieldName`）的做法。声明后：
    ///   - 注册时该字段的 `kind` 被提升为 `FieldKind::AssetRef`（值形状不变，仍是路径）；
    ///   - 检查器用 `AssetType` 决定浏览过滤/拖放后缀，命名不再影响行为；
    ///   - 引擎侧（导出/依赖收集/将来的资产数据库）能**枚举**全部资产引用，
    ///     不必再靠遍历字符串猜（`AUDIT.md` D8 的根因）。
    AssetType   assetType = AssetType::None;
};

struct FieldInfo {
    std::string name;
    size_t      offset = 0;
    size_t      size   = 0;
    std::string typeName;
    std::vector<FieldMeta> meta;  ///< 字段元数据（编辑器属性面板用）

    // ── P20: 组件引用字段（ComponentRef<T>）──
    // refType 非空时本字段是"组件引用"：字段内存放目标组件的持久 UUID（8 字节），
    // 编辑器渲染为拖拽引用控件，序列化按 uint64 直读直写。
    std::string refType;  ///< 引用目标类型名（归一化，无命名空间前缀；空 = 普通字段）

    /// 是否为组件引用字段（ComponentRef<T>）
    bool isReference() const { return !refType.empty(); }

    // ═══════════════════════════════════════════════════════
    // Phase 1.4：语义类别 + 访问器
    //
    // 为什么要有这两个（见 ARCHITECTURE_ROADMAP.md §3.2）：
    //   - `kind` 让下游不再靠 `typeName` 字符串猜类型——它是**跨语言契约**，
    //     C# 的 `float` 与 C++ 的 `float` 映射到同一个 `FieldKind::Float`，
    //     序列化/检查器/撤销栈因此不需要为托管字段再写一遍。
    //   - `read` / `write` 让「值在哪里」变成可替换的。原生字段的访问器是
    //     成员指针解引用（`TypeInfoBuilder` 自动安装）；托管字段的访问器由
    //     脚本宿主提供，内部走 CLR 反射/GCHandle。**下游代码完全分不出差别**，
    //     这就是 Phase 3 不需要改动 Prefab / SceneSerializer / Inspector 的原因。
    //
    // 两者都为空/Unknown 时退化为 Phase 1.4 之前的行为：不可序列化、只读展示。
    // ═══════════════════════════════════════════════════════

    /// @brief 字段语义类别（`Unknown` = 不可编解码）
    FieldKind kind = FieldKind::Unknown;

    /// @brief 取值委托；为空表示本字段不支持统一取值（回退到 `offset` + `memcpy`）
    FieldReadFn  read;

    /// @brief 写值委托；返回 false 表示类型不兼容且字段未被修改
    FieldWriteFn write;

    /// @brief 是否有统一访问器（两者必须同时存在才有意义）
    bool hasAccessors() const { return read && write; }

    // ── Phase 1.6：容器字段的元素描述符 ──
    //
    // `kind == Container` 时生效：描述 `std::vector<T>` 的 `T`。
    // 为什么需要这两个字段：`FieldKind` 只说"这是个容器"，但不知道元素是什么。
    // 序列化/检查器要逐元素编解码就必须知道元素类型；而 `FieldInfo` 是**运行时**
    // 结构，拿不到 `T`（它已经在编译期被抹掉了）。元素是反射聚合体时，
    // `elementTypeName` 就是去 `TypeRegistry` 查成员字段的键。
    //
    // 嵌套层级不必体现在这里：`vector<SomeStruct>` 的元素按 `elementTypeName`
    // 查到 `TypeInfo` 后再逐字段处理，而那个结构体自己的容器字段**各有自己的
    // 描述符**，于是任意深度的聚合嵌套都成立，不需要递归描述符结构。

    /// @brief 容器元素语义类别（`kind != Container` 时无意义）
    FieldKind   elementKind = FieldKind::Unknown;

    /// @brief 容器元素是反射聚合体时的类型名（去命名空间前缀；否则为空）
    ///
    /// 非空 ⇔ `elementKind == Struct`。用它去 `TypeRegistry::Get` 取成员的
    /// `FieldInfo` 列表——这是"容器元素是聚合体"唯一可行的运行时表达。
    std::string elementTypeName;

    /**
     * @brief 生效的 `FieldKind`（`kind` 未设置时按类型名 + 宽度回退推导）
     *
     * 为什么需要这个回退：`kind` 由 `TypeInfoBuilder` 在注册时填。但 `FieldInfo`
     * 是公开结构体，插件、单元测试、编辑器都可能**手工构造**它（只填
     * `typeName` / `offset` / `size`），那类字段的 `kind` 会是默认的 `Unknown`。
     * 若下游只看 `kind`，这些字段会突然全部变成"不可序列化"——这是
     * Phase 1.4 之前不存在的行为倒退。
     *
     * 回退推导用的正是旧实现的判定逻辑（`FieldKindFromTypeName`），因此
     * **手工构造的字段行为与重构前完全一致**；只有走 builder 注册的字段才享受
     * 编译期精确推导（不透明类型不再有"4 字节就按 int32"的风险）。
     */
    FieldKind effectiveKind() const {
        if (kind != FieldKind::Unknown) return kind;
        if (typeName.empty()) return FieldKind::Unknown;
        return FieldKindFromTypeName(typeName, size);
    }

    // ── P1-1: 运行时字段读写 ──────────────────────────
    // 调用者自行保证缓冲区大小匹配 size 字段

    /// 获取可变对象中字段的指针（用于 in-place 修改）
    void* GetFieldPtr(void* obj) const {
        return static_cast<char*>(obj) + offset;
    }

    /// 获取 const 对象中字段的指针（只读）
    const void* GetFieldPtr(const void* obj) const {
        return static_cast<const char*>(obj) + offset;
    }

    /// 将字段值拷贝到 outBuffer（调用者确保 outBuffer 至少 size 字节）
    void GetValue(const void* obj, void* outBuffer) const {
        std::memcpy(outBuffer, static_cast<const char*>(obj) + offset, size);
    }

    /// 将 value 内容写入到字段（调用者确保 value 指向至少 size 字节的有效数据）
    void SetValue(void* obj, const void* value) const {
        std::memcpy(static_cast<char*>(obj) + offset, value, size);
    }

    /**
     * @brief 统一取值入口（**下游一律走这里，不要再用 `GetFieldPtr` + 强转**）
     *
     * 有访问器时用访问器；否则按 `effectiveKind()` 从 `obj + offset` 直接读。
     * 两者都没有时返回 `Unknown` 的 `FieldValue`，调用方据此跳过。
     */
    FieldValue ReadValue(const void* obj) const {
        if (read) return read(obj);
        const FieldKind k = effectiveKind();
        if (k == FieldKind::Unknown) return FieldValue{};
        return ReadRawValue(GetFieldPtr(obj), k);
    }

    /**
     * @brief 统一写值入口
     * @return 不兼容 / 不支持时返回 false，字段内容保持不变
     */
    bool WriteValue(void* obj, const FieldValue& value) const {
        if (write) return write(obj, value);
        const FieldKind k = effectiveKind();
        if (k == FieldKind::Unknown) return false;
        // 无访问器时的回退：按 kind 做类型化赋值。
        // 宽度不符直接拒绝——这正是 AUDIT.md S3 的防线。
        if (size != FieldKindSize(k)) return false;
        return WriteRawValue(GetFieldPtr(obj), k, value);
    }
};

/// 枚举常量
struct EnumValue {
    std::string name;   ///< 枚举项名称（如 "None"、"Left"））
    int64_t     value;  ///< 枚举项数值
};

/// 方法信息（由 SHIT_METHOD 生成）
struct MethodInfo {
    std::string name;           ///< 方法名
    std::string returnType;     ///< 返回类型名
    std::vector<std::string> paramTypes;  ///< 参数类型名列表
    /// 调用器：(obj, args) -> returnValue
    /// obj = 对象指针，args = 参数指针数组，返回值通过 void* 返回
    std::function<void*(void*, const void**)> invoker;
    std::vector<FieldMeta> meta;
};

/// 属性信息（由 SHIT_PROPERTY 生成，getter/setter 对）
struct PropertyInfo {
    std::string name;           ///< 属性名
    std::string typeName;       ///< 属性类型名
    std::string getterName;     ///< getter 方法名
    std::string setterName;     ///< setter 方法名（空 = 只读）
    /// getter 调用器：(obj) -> 指向值的指针（静态/线程局部存储）
    std::function<void*(void*)> getter;
    /// setter 调用器：(obj, value) 写入值
    std::function<void(void*, const void*)> setter;
    std::vector<FieldMeta> meta;

    /// @brief 属性语义类别（Phase 1.4：属性与字段共用同一套 JSON 编解码）
    ///
    /// 此前 `Prefab.cpp` 为属性单独维护了第二份类型白名单
    /// （`propertyToJson` / `propertyFromJson`），字段这边改了属性那边会漏。
    /// 有了 `kind` 后属性走 `FieldValue` 通道，第二份白名单被删除。
    FieldKind kind = FieldKind::Unknown;

    /// @brief 是否有 setter（只读属性无法恢复，不落盘）
    bool isWritable() const { return static_cast<bool>(setter); }
};

struct TypeInfo {
    /// @brief 稳定类型 ID（跨编译器、跨语言、可序列化；0 = 未分配/无效）
    ///
    /// 为什么需要它（Phase 1.1，见 ARCHITECTURE_ROADMAP.md §3.1）：
    ///   - `std::type_index` 是**进程内 RTTI 地址**，换编译器/换 DLL 就变，且 C# 侧
    ///     根本不存在对应物。要让 `Player.cs` 成为一个组件类型，身份必须与语言无关。
    ///   - 注册时由 TypeRegistry **单调分配、永不复用**，因此 `.scene` 里可以写 `typeId`
    ///     做「类型重命名迁移」的锚点（改名但 ID 不变 → 数据自动跟过去）。
    ///   - 同一进程内同一类型重复注册（热重载/插件重载）**保持原 ID**，使已加载场景
    ///     的组件身份不失效。
    uint32_t typeId = 0;

    /// @brief 命名空间限定名（"Shit::TransformComponent" / "MyGame::Player"）
    ///
    /// 解决 AUDIT.md S5：注册键原先是裸类型名，不同命名空间的同名类会互相覆盖。
    /// 裸名 `name` 保留，仅用于 `.scene` 向后兼容与编辑器显示。
    std::string  qualifiedName;

    std::string  name;
    /// @brief 显示名（脚本宿主 `[ScriptComponent(DisplayName=...)]`；空 = 用 `name`）
    std::string  displayName;
    /// @brief 组件分类（脚本宿主 `[ScriptComponent(Category=...)]`；空 = 默认分组）
    std::string  category;
    size_t       size = 0;
    const TypeInfo* baseType = nullptr;
    std::string  baseTypeName;      ///< 基类类型名（用于延迟解析，消除 SIOF）
    std::vector<FieldInfo> fields;
    std::vector<EnumValue> enumValues;  ///< 枚举常量列表（仅枚举类型使用）
    std::vector<MethodInfo> methods;    ///< 方法列表
    std::vector<PropertyInfo> properties;  ///< 属性列表

    // 用于 TypeRegistry::Get<T>() 的模板查询
    std::type_index typeIndex = typeid(nullptr);

    /// @brief 有效 ID（未分配时为 0，注册后必非 0）
    bool hasTypeId() const { return typeId != 0; }

    // ── P1-2: 工厂创建能力 ────────────────────────────
    // factory(void* memory) → void*
    //   memory != nullptr 时 placement new，否则 new T()
    std::function<void*(void*)> factory;

    /// 创建类型实例。传入 nullptr 则堆分配（new），否则 placement new 到给定地址
    void* Create(void* memory = nullptr) const {
        if (!factory) return nullptr;
        return factory(memory);
    }

    /// 注册来源（空 = 引擎内置，否则为插件名，用于卸载时批量清理）
    std::string source;
};

} // namespace Shit
