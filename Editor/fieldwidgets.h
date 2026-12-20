#ifndef FIELDWIDGETS_H
#define FIELDWIDGETS_H

// ═══════════════════════════════════════════════════════════════════
// 字段控件注册表（Phase 1.8）
//
// 背景：Phase 1.5 把检查器的字段编辑器收敛成了**一条** `switch (effectiveKind())`
// ——组件页、系统页、属性行共用。这已经消灭了两份逐行重复的实现，但那条 switch
// 仍是硬编码的：加一种 `FieldKind`（1.6 的 `Container`、1.7 的 `AssetRef`）就得回去
// 改检查器源码。注册表把「kind → 控件」变成**运行时表**，加新类型只是注册一行工厂。
//
// 这是 Unity `PropertyDrawer` 的等价物：自定义字段类型的控件由外部注册，
// 检查器本身不认识具体类型。托管字段（Phase 3）也将走这条表——脚本宿主注册
// 自己的工厂，检查器一行不用改。
// ═══════════════════════════════════════════════════════════════════

#include <ShitEngine/Reflection/FieldKind.h>
#include <ShitEngine/Reflection/TypeInfo.h>

#include <QWidget>

#include <functional>
#include <string>

namespace Shit {
class Component;
}

/// 字段编辑的宿主抽象：`Component` 与 `System` 都有 `onFieldChanged`，但类型无关。
/// 统一成 `void*` + 回调后，组件页/系统页/属性行共用同一个字段编辑器。
struct FieldHost {
    void *obj = nullptr;                     ///< Component* / System*（同一对象指针）
    /// 用于按 UUID 解析引用目标的 Component（系统字段无场景归属时留空）
    Shit::Component *sceneOwner = nullptr;
    std::function<void(const std::string &)> notifyChanged;  ///< 宿主 onFieldChanged（写值后调用）
    std::function<void()> onEditBegin;       ///< 一次编辑开始（撤销 begin + dirty，须在写值前）
    std::function<void()> onEditCommit;      ///< 一次编辑结束（撤销 commit）
};

/// 控件工厂的输入：字段本身 + 宿主 + 三个已封装的读写动作。
///
/// 为什么把 `write` / `mutate` / `commit` 预先包好而不是让工厂自己拼：
/// 三者都夹着撤销栈的 begin/commit 与宿主的 `onFieldChanged` 通知，顺序错了就是
/// 「改了值但撤销栈没拍到改前状态」或「引擎状态没重建」。这类时序只应写一次。
/// 注意 `write` 里的 `onEditBegin` 必须在写值**之前**调用。
struct FieldEditContext {
    void *obj = nullptr;                  ///< 字段所在对象
    Shit::FieldInfo field;                ///< 字段信息（按值持有：访问器是 std::function，复制比跨帧解引用稳）
    QWidget *parent = nullptr;            ///< 行控件的父窗口
    /// 用于按 UUID 解析引用目标组件的场景归属（组件字段传自身，系统字段传 nullptr：
    /// 系统没有场景归属，引用控件会退化为只显示 UUID）
    Shit::Component *sceneOwner = nullptr;
    /// 该字段是否只读（`meta->readOnly || !field.write`）。工厂据此禁用拖放、
    /// 隐藏清除按钮等——只读字段渲染成可编辑控件会让输入被静默丢弃。
    bool readOnly = false;

    /// 写入一个完整的 `FieldValue`
    std::function<void(const Shit::FieldValue &)> write;
    /// 读-改-写：复合值（Vector2 / Color / Rect / 容器）用，避免逐分量构造整个值
    std::function<void(const std::function<void(Shit::FieldValue &)> &)> mutate;
    /// 提交一次编辑（撤销栈 commit 点）
    std::function<void()> commit;

    /// 取字段的编辑元数据（可多条；取第一条，与 Phase 1.5 之前的 `metaOf` 一致）
    const Shit::FieldMeta *meta() const {
        return field.meta.empty() ? nullptr : &field.meta[0];
    }
    /// 显示名（元数据优先，否则字段名）
    QString displayName() const;
};

/// 工厂产出：行控件 + 每帧回读函数
struct FieldWidgetResult {
    QWidget *widget = nullptr;             ///< 放进 QFormLayout 的行控件（空 = 用占位标签）
    /// 引擎值 → 控件的每帧回读（`Inspector::refresh` 逐行调用）。
    /// 空表示该控件不需要回读（如纯占位标签）。
    std::function<void()> readback;
};

using FieldWidgetFactory = std::function<FieldWidgetResult(const FieldEditContext &)>;

// ═══════════════════════════════════════════════════════════════
// 注册表
// ═══════════════════════════════════════════════════════════════

/// 按 `FieldKind` 注册控件工厂（覆盖同名 kind 的旧工厂）
void registerFieldWidget(Shit::FieldKind kind, FieldWidgetFactory factory);

/// 查工厂（未注册返回空）
const FieldWidgetFactory *fieldWidgetFactoryFor(Shit::FieldKind kind);

/// 注册全部内置 kind 的控件工厂（幂等；检查器构造时调用一次）
void registerBuiltinFieldWidgets();

// ═══════════════════════════════════════════════════════════════
// 共享辅助（检查器与各工厂共用）
// ═══════════════════════════════════════════════════════════════

/// 类型名归一化：去 `Shit::` 前缀（引擎头内为 "Vector2"，插件全局引用为 "Shit::Vector2"）
QString normalizeTypeName(const std::string &name);

/// 字段的显示名（`FieldMeta::displayName` 优先，否则字段名）
QString fieldDisplayName(const Shit::FieldInfo &field);

/// 按 `FieldKind` 格式化 `FieldValue`（只读展示用）
QString formatFieldValue(const Shit::FieldValue &v);

/// 不可编解码字段的占位文本：`<类型名>`
QString fieldPlaceholder(const Shit::FieldInfo &field);

/// 枚举常量表查找（按类型名；未注解枚举返回空）
const Shit::TypeInfo *enumInfoForField(const Shit::FieldInfo &field);

#endif // FIELDWIDGETS_H
