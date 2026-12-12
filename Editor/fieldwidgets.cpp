#include "fieldwidgets.h"

#include "dnd.h"
#include "pathfieldwidget.h"

#include <ShitEngine/Scene/Scene.h>
#include <ShitEngine/GameObject/GameObject.h>
#include <ShitEngine/Component/Component.h>
#include <ShitEngine/Reflection/TypeRegistry.h>

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <cstdint>
#include <limits>
#include <map>
#include <typeindex>

namespace {

// ═══════════════════════════════════════════════════════════════
// 组件引用字段（ComponentRef<T>）——拖拽赋引用
// ═══════════════════════════════════════════════════════════════

/// component 能否赋给 refType 引用字段（沿反射基类链向上查找，与运行期 dynamic_cast 语义一致）
bool isAssignable(const Shit::Component *component, const std::string &refType)
{
    const QString target = normalizeTypeName(refType);
    const Shit::TypeInfo *ti = Shit::TypeRegistry::Get(std::type_index(typeid(*component)));
    for (; ti; ti = ti->baseType) {
        if (normalizeTypeName(ti->name) == target) return true;
    }
    return false;
}

/// 组件引用字段的编辑控件：显示当前引用目标 + 拖放目标 + 清除按钮
///
/// 读写一律走 `FieldInfo::ReadValue` / `WriteValue`（Phase 1.5），不再
/// `memcpy(GetFieldPtr)`。这不只是洁癖：托管组件的引用字段值不在 C++ 对象内存里，
/// 走访问器后这个控件对托管组件**直接可用**，不需要第二份实现。
class RefFieldWidget : public QWidget
{
public:
    using OnChanged = std::function<void()>;

    /// @param obj        字段所在对象（`Component` 或 `System`，访问器只把它当 `void*`）
    /// @param sceneOwner 用于按 UUID 解析目标组件的 `Component`（系统字段传 nullptr：
    ///                   没有场景归属，控件退化为只显示 UUID 的只读形态）
    /// @param writeRef   写引用 UUID 的回调。**必须**经由检查器的统一写值路径传入，
    ///                   因为那里夹着撤销栈的 begin（before 快照）+ commit +
    ///                   `onFieldChanged` 通知。此前本控件自己 `m_field.WriteValue`
    ///                   之后才调 `onChanged`，撤销栈的 before 快照拍到的是**改后**
    ///                   状态，begin 与 commit 相等 → 引用字段的修改根本不入撤销栈。
    RefFieldWidget(void *obj, Shit::Component *sceneOwner, const Shit::FieldInfo &field,
                   std::function<void(uint64_t)> writeRef, OnChanged onChanged, QWidget *parent)
        : QWidget(parent)
        , m_obj(obj)
        , m_field(field)
        , m_scene(sceneOwner && sceneOwner->getOwner() ? sceneOwner->getOwner()->getScene() : nullptr)
        , m_writeRef(std::move(writeRef))
        , m_onChanged(std::move(onChanged))
    {
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);

        m_label = new QLabel(this);
        m_label->setFrameStyle(QFrame::StyledPanel);
        m_label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_label->setMinimumHeight(22);
        m_label->setToolTip(tr("把检查器里的组件标题、或场景树中的对象拖到这里赋引用"));

        m_clear = new QToolButton(this);
        m_clear->setText(tr("✕"));
        m_clear->setToolTip(tr("清除引用"));

        layout->addWidget(m_label, 1);
        layout->addWidget(m_clear);

        setAcceptDrops(true);

        connect(m_clear, &QToolButton::clicked, this, [this] {
            m_writeRef(0);   // 经统一写值路径：撤销 begin/commit + onFieldChanged 都在里面
            refresh();
        });

        refresh();
    }

    /// 引擎 → 控件回读（检查器每帧 refresh 调用；目标销毁后自动显示 None）
    void refresh()
    {
        const uint64_t uuid = fieldUuid();
        const QString type = QString::fromStdString(m_field.refType);
        if (!m_scene || uuid == 0) {
            m_label->setText(tr("None (%1)").arg(type));
            return;
        }
        Shit::Component *target = m_scene->componentByUuid(uuid);
        if (!target) {
            m_label->setText(tr("None (%1)").arg(type));   // 目标已销毁/跨场景
            return;
        }
        const Shit::TypeInfo *ti = Shit::TypeRegistry::Get(std::type_index(typeid(*target)));
        const QString typeName = ti ? normalizeTypeName(ti->name) : tr("?");
        const QString ownerName = target->getOwner()
            ? QString::fromStdString(target->getOwner()->getName()) : tr("?");
        m_label->setText(QString("%1 (%2)").arg(ownerName, typeName));
    }
    /// 只读模式：隐藏清除按钮、拒绝拖放（readOnly 元数据的引用字段）
    void setReadOnly(bool readOnly)
    {
        m_clear->setVisible(!readOnly);
        setAcceptDrops(!readOnly);
    }

protected:
    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (resolveDrop(event->mimeData()))
            event->acceptProposedAction();
    }

    void dragMoveEvent(QDragMoveEvent *event) override
    {
        if (resolveDrop(event->mimeData()))
            event->acceptProposedAction();
    }

    void dropEvent(QDropEvent *event) override
    {
        if (Shit::Component *target = resolveDrop(event->mimeData())) {
            m_writeRef(target->getUuid());   // 统一写值路径（撤销 + onFieldChanged）
            refresh();
            event->acceptProposedAction();
        }
    }

private:
    /// 读引用目标 UUID —— 走统一取值入口（托管组件同样可用）
    uint64_t fieldUuid() const
    {
        const Shit::FieldValue v = m_field.ReadValue(m_obj);
        return v.kind == Shit::FieldKind::Unknown ? 0 : v.asUInt64();
    }

    /// 从拖拽数据解析出可赋值的组件（类型不符/跨场景/空返回 nullptr）
    Shit::Component *resolveDrop(const QMimeData *mime) const
    {
        if (!mime || !m_scene || !mime->hasFormat(QString::fromLatin1(kDndComponentRef)))
            return nullptr;
        const auto items = decodeComponentRefs(mime->data(QString::fromLatin1(kDndComponentRef)));
        for (const auto &item : items) {
            const quint64 uuid = item.first;
            Shit::Component *comp = m_scene->componentByUuid(uuid);
            if (comp && isAssignable(comp, m_field.refType))
                return comp;
        }
        return nullptr;
    }

    void *m_obj;
    Shit::FieldInfo m_field;
    Shit::Scene *m_scene;
    std::function<void(uint64_t)> m_writeRef;
    OnChanged m_onChanged;
    QLabel *m_label;
    QToolButton *m_clear;
};

// ── 控件工厂小工具 ─────────────────────────────────────────

/// 通用浮点编辑框（Vector2 / Rect 分量用）
QDoubleSpinBox *makeSpin(float value)
{
    auto *box = new QDoubleSpinBox;
    box->setRange(-1e6, 1e6);
    box->setSingleStep(0.1);
    box->setDecimals(3);
    box->setValue(value);
    return box;
}

/// 把若干控件横排成一行（复合字段用），返回容器
QWidget *rowOf(QWidget *parent, const QList<QDoubleSpinBox *> &boxes)
{
    auto *row = new QWidget(parent);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    for (auto *box : boxes)
        layout->addWidget(box);
    return row;
}

} // namespace

// ═══════════════════════════════════════════════════════════════
// 共享辅助实现
// ═══════════════════════════════════════════════════════════════

QString FieldEditContext::displayName() const
{
    if (const Shit::FieldMeta *m = meta(); m && !m->displayName.empty())
        return QString::fromStdString(m->displayName);
    return QString::fromStdString(field.name);
}

QString normalizeTypeName(const std::string &name)
{
    QString q = QString::fromStdString(name);
    return q.remove("Shit::");
}

QString fieldDisplayName(const Shit::FieldInfo &field)
{
    if (!field.meta.empty() && !field.meta[0].displayName.empty())
        return QString::fromStdString(field.meta[0].displayName);
    return QString::fromStdString(field.name);
}

QString formatFieldValue(const Shit::FieldValue &v)
{
    switch (v.kind) {
    case Shit::FieldKind::Bool:
        return v.b ? QObject::tr("是") : QObject::tr("否");
    case Shit::FieldKind::Int32:
    case Shit::FieldKind::Int64:
    case Shit::FieldKind::Enum:
        return QString::number(static_cast<qlonglong>(v.asInt64()));
    case Shit::FieldKind::UInt32:
    case Shit::FieldKind::UInt64:
        return QString::number(static_cast<qulonglong>(v.asUInt64()));
    case Shit::FieldKind::Float:
        return QString::number(v.asDouble(), 'g', 6);
    case Shit::FieldKind::Double:
        return QString::number(v.d, 'g', 10);
    case Shit::FieldKind::String:
        return QString::fromStdString(v.str);
    case Shit::FieldKind::Vector2:
        return QString("(%1, %2)").arg(v.vec2.x).arg(v.vec2.y);
    case Shit::FieldKind::Color:
        return QString("RGBA(%1, %2, %3, %4)")
            .arg(v.color.red).arg(v.color.green).arg(v.color.blue).arg(v.color.alpha);
    case Shit::FieldKind::Rect:
        return QString("(%1, %2, %3 × %4)").arg(v.rect.x).arg(v.rect.y).arg(v.rect.w).arg(v.rect.h);
    case Shit::FieldKind::ComponentRef: {
        const auto uuid = static_cast<qulonglong>(v.asUInt64());
        return uuid == 0 ? QObject::tr("None") : QString::number(uuid);
    }
    case Shit::FieldKind::Container:
        // 容器摘要（避免只读容器字段显示成空字符串）
        return QObject::tr("%1 个元素").arg(static_cast<qlonglong>(v.elements.size()));
    case Shit::FieldKind::Struct: {
        // 聚合体：`{成员数}` 摘要（逐字段展开属容器列表编辑器的一部分）
        return QObject::tr("{%1}").arg(static_cast<qlonglong>(v.members.size()));
    }
    case Shit::FieldKind::Unknown:
        break;
    }
    return QString();
}

QString fieldPlaceholder(const Shit::FieldInfo &field)
{
    // 类型名归一化后展示（"Shit::Vector2" → "Vector2"）
    const std::string &t = field.typeName;
    return QString("<%1>").arg(normalizeTypeName(t));
}

const Shit::TypeInfo *enumInfoForField(const Shit::FieldInfo &field)
{
    const QString bare = normalizeTypeName(field.typeName);
    if (bare.isEmpty() || bare.contains(':')) return nullptr;
    const Shit::TypeInfo *ti = Shit::TypeRegistry::Get(bare.toStdString());
    if (ti && !ti->enumValues.empty()) return ti;
    return nullptr;
}

// ═══════════════════════════════════════════════════════════════
// 注册表存储
// ═══════════════════════════════════════════════════════════════

namespace {

/// kind → 工厂。用 `std::map` 而非 `unordered_map`：这里没有性能诉求，
/// 而 `std::map` 保证**地址稳定**（`fieldWidgetFactoryFor` 返回指向元素的指针，
/// 其它 kind 的注册不会让它失效）。`unordered_map` 的 rehash 会让那个指针悬垂。
std::map<Shit::FieldKind, FieldWidgetFactory> &registry()
{
    static std::map<Shit::FieldKind, FieldWidgetFactory> s_registry;
    return s_registry;
}

} // namespace

void registerFieldWidget(Shit::FieldKind kind, FieldWidgetFactory factory)
{
    registry()[kind] = std::move(factory);
}

const FieldWidgetFactory *fieldWidgetFactoryFor(Shit::FieldKind kind)
{
    const auto &r = registry();
    const auto it = r.find(kind);
    return it == r.end() ? nullptr : &it->second;
}

// ═══════════════════════════════════════════════════════════════
// 内置控件工厂
// ═══════════════════════════════════════════════════════════════

namespace {

/// 不可编解码字段的占位（`<类型名>`）——**绝不**尝试读值：
/// 按错误宽度读就是内存破坏（AUDIT.md S3）
FieldWidgetResult placeholderWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    r.widget = new QLabel(fieldPlaceholder(ctx.field), ctx.parent);
    return r;
}

/// 只读展示（值仍每帧回读：播放态运行值实时可见）
FieldWidgetResult readOnlyWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    auto *label = new QLabel(ctx.parent);
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    auto refresh = [label, f, obj] {
        const Shit::FieldValue v = f.ReadValue(obj);
        label->setText(v.kind == Shit::FieldKind::Unknown ? fieldPlaceholder(f)
                                                          : formatFieldValue(v));
    };
    refresh();
    r.widget = label;
    r.readback = refresh;
    return r;
}

/// 布尔 → 复选框
FieldWidgetResult boolWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    auto *check = new QCheckBox(ctx.parent);
    check->setChecked(ctx.field.ReadValue(ctx.obj).b);
    auto write = ctx.write;
    auto commit = ctx.commit;
    QObject::connect(check, &QCheckBox::toggled, check, [write, commit](bool on) {
        write(Shit::FieldValue::MakeBool(on));
        commit();   // 勾选是离散动作，立即提交
    });
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    r.widget = check;
    r.readback = [check, f, obj] {
        check->blockSignals(true);
        check->setChecked(f.ReadValue(obj).b);
        check->blockSignals(false);
    };
    return r;
}

/// 32 位整数 → SpinBox
FieldWidgetResult int32Widget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    const Shit::FieldMeta *meta = ctx.meta();
    auto *box = new QSpinBox(ctx.parent);
    if (meta && meta->range.min != meta->range.max) {
        box->setRange(static_cast<int>(meta->range.min), static_cast<int>(meta->range.max));
    } else {
        box->setRange(std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
    }
    if (meta && meta->step > 0.0f) box->setSingleStep(static_cast<int>(meta->step));
    box->setValue(static_cast<int>(ctx.field.ReadValue(ctx.obj).asInt64()));
    auto write = ctx.write;
    auto commit = ctx.commit;
    QObject::connect(box, &QSpinBox::valueChanged, box, [write](int v) {
        write(Shit::FieldValue::MakeInt32(v));
    });
    QObject::connect(box, &QSpinBox::editingFinished, box, [commit] { commit(); });
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    r.widget = box;
    r.readback = [box, f, obj] {
        box->blockSignals(true);
        box->setValue(static_cast<int>(f.ReadValue(obj).asInt64()));
        box->blockSignals(false);
    };
    return r;
}

/// 64 位 / 无符号整数 → 带正则校验的文本框
/// （QSpinBox 只有 int 宽，装不下 int64 与 uint32 上界）
FieldWidgetResult wideIntWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    const bool isSigned = (ctx.field.effectiveKind() == Shit::FieldKind::Int64);
    auto *edit = new QLineEdit(ctx.parent);
    edit->setValidator(new QRegularExpressionValidator(
        QRegularExpression(isSigned ? "-?\\d{0,19}" : "\\d{0,20}"), edit));
    edit->setText(formatFieldValue(ctx.field.ReadValue(ctx.obj)));
    auto write = ctx.write;
    auto commit = ctx.commit;
    QObject::connect(edit, &QLineEdit::editingFinished, edit,
                     [edit, write, commit, isSigned] {
        bool ok = false;
        if (isSigned) {
            const qlonglong v = edit->text().toLongLong(&ok);
            if (ok) write(Shit::FieldValue::MakeInt64(v));
        } else {
            const qulonglong v = edit->text().toULongLong(&ok);
            if (ok) write(Shit::FieldValue::MakeUInt64(v));
        }
        if (ok) commit();
    });
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    r.widget = edit;
    r.readback = [edit, f, obj] {
        if (edit->hasFocus()) return;   // 用户正在输入时不回写
        edit->setText(formatFieldValue(f.ReadValue(obj)));
    };
    return r;
}

/// 浮点 → DoubleSpinBox（`Float` 与 `Double` 共用，精度不同）
FieldWidgetResult floatingWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    const Shit::FieldMeta *meta = ctx.meta();
    const bool isDouble = (ctx.field.effectiveKind() == Shit::FieldKind::Double);
    auto *box = new QDoubleSpinBox(ctx.parent);
    if (meta && meta->range.min != meta->range.max) {
        box->setRange(meta->range.min, meta->range.max);
    } else {
        box->setRange(isDouble ? -1e15 : -1e6, isDouble ? 1e15 : 1e6);
    }
    box->setSingleStep(meta && meta->step > 0.0f ? meta->step : (isDouble ? 0.001 : 0.1));
    box->setDecimals(isDouble ? 6 : 3);
    box->setValue(ctx.field.ReadValue(ctx.obj).asDouble());
    auto write = ctx.write;
    auto commit = ctx.commit;
    QObject::connect(box, &QDoubleSpinBox::valueChanged, box, [write, isDouble](double v) {
        write(isDouble ? Shit::FieldValue::MakeDouble(v)
                       : Shit::FieldValue::MakeFloat(static_cast<float>(v)));
    });
    QObject::connect(box, &QDoubleSpinBox::editingFinished, box, [commit] { commit(); });
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    r.widget = box;
    r.readback = [box, f, obj] {
        box->blockSignals(true);
        box->setValue(f.ReadValue(obj).asDouble());
        box->blockSignals(false);
    };
    return r;
}

/// 字符串 → 路径控件（资产类型已声明 / 字段名语义命中）/ 普通文本框
FieldWidgetResult stringWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    auto write = ctx.write;
    auto commit = ctx.commit;

    // 路径语义的两条来源，**声明优先**（Phase 1.7）：
    //   1. 显式 `SHIT_META(.assetType = ...)` —— 注解，命名无关，可靠；
    //   2. 字段名关键字兜底 —— 兼容尚未标注的旧字段（`m_texturePath` 等）。
    // 两者都没有才退化成纯文本框。
    const Shit::FieldMeta *meta = ctx.meta();
    PathFieldSpec spec;
    if (meta && meta->assetType != Shit::AssetType::None)
        spec = pathSpecForAssetType(meta->assetType);
    else
        spec = pathSpecForFieldName(f.name);

    if (spec.isPath) {
        auto *pathField = new PathFieldWidget(spec, ctx.parent);
        pathField->setPath(QString::fromStdString(f.ReadValue(obj).str));
        QObject::connect(pathField, &PathFieldWidget::pathCommitted, pathField,
                         [write, commit](const QString &stored) {
                             write(Shit::FieldValue::MakeString(stored.toStdString()));
                             commit();   // 一次一提交
                         });
        r.widget = pathField;
        r.readback = [pathField, f, obj] {
            if (pathField->isEditing()) return;   // 用户正在手输时不回写（防抹掉未提交输入）
            pathField->setPath(QString::fromStdString(f.ReadValue(obj).str));
        };
        return r;
    }

    auto *edit = new QLineEdit(QString::fromStdString(f.ReadValue(obj).str), ctx.parent);
    QObject::connect(edit, &QLineEdit::textChanged, edit, [write](const QString &text) {
        write(Shit::FieldValue::MakeString(text.toStdString()));
    });
    QObject::connect(edit, &QLineEdit::editingFinished, edit, [commit] { commit(); });
    r.widget = edit;
    r.readback = [edit, f, obj] {
        if (edit->hasFocus()) return;   // 用户正在输入时不回写（防光标跳行尾/抹掉输入）
        edit->blockSignals(true);
        edit->setText(QString::fromStdString(f.ReadValue(obj).str));
        edit->blockSignals(false);
    };
    return r;
}

/// Vector2 → 双分量
FieldWidgetResult vector2Widget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    const Shit::Vector2 v0 = ctx.field.ReadValue(ctx.obj).vec2;
    auto *xBox = makeSpin(v0.x);
    auto *yBox = makeSpin(v0.y);
    auto mutate = ctx.mutate;
    auto commit = ctx.commit;
    QObject::connect(xBox, &QDoubleSpinBox::valueChanged, xBox, [mutate](double v) {
        mutate([v](Shit::FieldValue &fv) { fv.vec2.x = static_cast<float>(v); });
    });
    QObject::connect(yBox, &QDoubleSpinBox::valueChanged, yBox, [mutate](double v) {
        mutate([v](Shit::FieldValue &fv) { fv.vec2.y = static_cast<float>(v); });
    });
    QObject::connect(xBox, &QDoubleSpinBox::editingFinished, xBox, [commit] { commit(); });
    QObject::connect(yBox, &QDoubleSpinBox::editingFinished, yBox, [commit] { commit(); });
    r.widget = rowOf(ctx.parent, { xBox, yBox });
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    r.readback = [xBox, yBox, f, obj] {
        const Shit::Vector2 v = f.ReadValue(obj).vec2;
        xBox->blockSignals(true);
        yBox->blockSignals(true);
        xBox->setValue(v.x);
        yBox->setValue(v.y);
        xBox->blockSignals(false);
        yBox->blockSignals(false);
    };
    return r;
}

/// Color（4×uint8）→ 色块按钮 + QColorDialog
FieldWidgetResult colorWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    auto *btn = new QPushButton(ctx.parent);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(QObject::tr("点击选择颜色"));

    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    auto paint = [btn, f, obj] {
        const Shit::Color c = f.ReadValue(obj).color;
        btn->setText(QString("%1, %2, %3, %4")
                         .arg(c.red).arg(c.green).arg(c.blue).arg(c.alpha));
        // 浅色底用深字、深色底用浅字，否则色块上的数字看不见
        const int luma = (c.red * 299 + c.green * 587 + c.blue * 114) / 1000;
        btn->setStyleSheet(QString(
            "QPushButton { text-align: left; padding: 3px 6px; border: 1px solid #3a4a5a;"
            "              border-radius: 3px; background: rgb(%1,%2,%3); color: %4; }")
            .arg(c.red).arg(c.green).arg(c.blue)
            .arg(luma > 140 ? QStringLiteral("#101010") : QStringLiteral("#f0f0f0")));
    };
    paint();

    auto mutate = ctx.mutate;
    auto commit = ctx.commit;
    QObject::connect(btn, &QPushButton::clicked, btn, [btn, f, obj, mutate, commit, paint] {
        const Shit::Color c = f.ReadValue(obj).color;
        const QColor picked = QColorDialog::getColor(
            QColor(c.red, c.green, c.blue, c.alpha), btn, QObject::tr("选择颜色"),
            QColorDialog::ShowAlphaChannel);
        if (!picked.isValid()) return;   // 取消
        mutate([&picked](Shit::FieldValue &fv) {
            fv.color = Shit::Color{
                static_cast<std::uint8_t>(picked.red()),
                static_cast<std::uint8_t>(picked.green()),
                static_cast<std::uint8_t>(picked.blue()),
                static_cast<std::uint8_t>(picked.alpha()) };
        });
        paint();
        commit();
    });

    r.widget = btn;
    r.readback = paint;
    return r;
}

/// Rect（x, y, w, h）→ 四分量
FieldWidgetResult rectWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    const Shit::Rect r0 = ctx.field.ReadValue(ctx.obj).rect;
    auto *xBox = makeSpin(r0.x);
    auto *yBox = makeSpin(r0.y);
    auto *wBox = makeSpin(r0.w);
    auto *hBox = makeSpin(r0.h);
    auto mutate = ctx.mutate;
    auto commit = ctx.commit;
    auto bind = [&](QDoubleSpinBox *box, int comp) {
        QObject::connect(box, &QDoubleSpinBox::valueChanged, box, [mutate, comp](double v) {
            mutate([v, comp](Shit::FieldValue &fv) {
                // 注意：不能把局部数组命名为 slots —— Qt 把 `slots` 定义成宏
                float *parts[4] = { &fv.rect.x, &fv.rect.y, &fv.rect.w, &fv.rect.h };
                *parts[comp] = static_cast<float>(v);
            });
        });
        QObject::connect(box, &QDoubleSpinBox::editingFinished, box, [commit] { commit(); });
    };
    bind(xBox, 0);
    bind(yBox, 1);
    bind(wBox, 2);
    bind(hBox, 3);
    r.widget = rowOf(ctx.parent, { xBox, yBox, wBox, hBox });
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    r.readback = [xBox, yBox, wBox, hBox, f, obj] {
        const Shit::Rect rect = f.ReadValue(obj).rect;
        for (auto *b : { xBox, yBox, wBox, hBox }) b->blockSignals(true);
        xBox->setValue(rect.x);
        yBox->setValue(rect.y);
        wBox->setValue(rect.w);
        hBox->setValue(rect.h);
        for (auto *b : { xBox, yBox, wBox, hBox }) b->blockSignals(false);
    };
    return r;
}

/// 枚举：有常量表（SHIT_ENUM）→ 下拉；没有（如 TextAnchor / RigidBody2D::Type
/// 这类未注解枚举）→ 按底层 int32 编辑，比"只读展示"更有用且同样安全
FieldWidgetResult enumWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;
    auto write = ctx.write;
    auto commit = ctx.commit;

    if (const Shit::TypeInfo *enumType = enumInfoForField(f)) {
        auto *combo = new QComboBox(ctx.parent);
        const int cur = static_cast<int>(f.ReadValue(obj).asInt64());
        int sel = 0;
        for (size_t i = 0; i < enumType->enumValues.size(); ++i) {
            combo->addItem(QString::fromStdString(enumType->enumValues[i].name),
                           static_cast<int>(enumType->enumValues[i].value));
            if (enumType->enumValues[i].value == cur) sel = static_cast<int>(i);
        }
        combo->setCurrentIndex(sel);
        QObject::connect(combo, &QComboBox::currentIndexChanged, combo,
                         [write, commit, combo] {
            write(Shit::FieldValue::MakeEnum(combo->currentData().toInt()));
            commit();
        });
        r.widget = combo;
        r.readback = [combo, f, obj] {
            const int idx = combo->findData(static_cast<int>(f.ReadValue(obj).asInt64()));
            combo->blockSignals(true);
            combo->setCurrentIndex(idx >= 0 ? idx : 0);
            combo->blockSignals(false);
        };
        return r;
    }

    auto *box = new QSpinBox(ctx.parent);
    box->setRange(std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
    box->setValue(static_cast<int>(f.ReadValue(obj).asInt64()));
    QObject::connect(box, &QSpinBox::valueChanged, box, [write](int v) {
        write(Shit::FieldValue::MakeEnum(v));
    });
    QObject::connect(box, &QSpinBox::editingFinished, box, [commit] { commit(); });
    r.widget = box;
    r.readback = [box, f, obj] {
        box->blockSignals(true);
        box->setValue(static_cast<int>(f.ReadValue(obj).asInt64()));
        box->blockSignals(false);
    };
    return r;
}

/// 组件引用 → 拖拽引用控件
///
/// 判定用 `refType` 而非 `kind`：`refType` 是扫描器显式标记的，比类型名/kind
/// 推导可靠（`FieldCodec` 里也做了同一条兜底）。
FieldWidgetResult componentRefWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    auto write = ctx.write;
    auto commit = ctx.commit;
    auto *widget = new RefFieldWidget(
        ctx.obj, ctx.sceneOwner, ctx.field,
        // 引用变更是一次离散提交：走统一写完值后立刻 commit
        [write, commit](uint64_t uuid) {
            write(Shit::FieldValue::MakeComponentRef(uuid));
            commit();
        },
        nullptr,   // onChanged：已由 write/commit 承担
        ctx.parent);
    if (ctx.readOnly) widget->setReadOnly(true);
    r.widget = widget;
    r.readback = [widget] { widget->refresh(); };
    return r;
}

/// 容器 → 只读摘要（元素数量 + 前几个元素）
///
/// 为什么不是可编辑控件：`vector<T>` 的通用编辑 UI 需要"增删元素 + 逐元素编辑"，
/// 而每个元素可能又是聚合体（要递归渲染一整行表单）。那不是 `QFormLayout` 一行
/// 能容纳的东西——Unity 用的是可折叠 ReorderableList。这里先给**可读的诊断视图**
/// （数量 + 内容摘要），真正的列表编辑器留给后续阶段；刷图/剪辑这类实际编辑
/// 已有专用面板（视口刷图工具 / AnimationDock / AnimatorDock）。
///
/// 关键：这个分支**绝不**渲染成可编辑控件。容器没有定长载荷，写回要整段替换，
/// 让用户在单行文本框里编辑 JSON 会绕过所有校验。
FieldWidgetResult containerWidget(const FieldEditContext &ctx)
{
    FieldWidgetResult r;
    const Shit::FieldInfo f = ctx.field;
    void *obj = ctx.obj;

    auto *label = new QLabel(ctx.parent);
    label->setWordWrap(true);

    auto describe = [](const Shit::FieldValue &v) -> QString {
        if (v.elements.empty()) return QObject::tr("（空，0 个元素）");
        QStringList parts;
        const int shown = qMin<int>(6, static_cast<int>(v.elements.size()));
        for (int i = 0; i < shown; ++i) {
            const Shit::FieldValue &e = v.elements[static_cast<size_t>(i)];
            if (e.kind == Shit::FieldKind::Struct)
                parts << QString("{%1}").arg(static_cast<qlonglong>(e.members.size()));
            else
                parts << formatFieldValue(e);
        }
        QString joined = parts.join(", ");
        if (static_cast<int>(v.elements.size()) > shown) joined += " …";
        return QObject::tr("%1 个元素: %2")
            .arg(static_cast<qlonglong>(v.elements.size())).arg(joined);
    };

    auto refresh = [label, f, obj, describe] {
        const Shit::FieldValue v = f.ReadValue(obj);
        if (v.kind != Shit::FieldKind::Container) {
            label->setText(fieldPlaceholder(f));
            return;
        }
        label->setText(describe(v));
    };
    refresh();

    r.widget = label;
    r.readback = refresh;
    return r;
}

} // namespace

void registerBuiltinFieldWidgets()
{
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    registerFieldWidget(Shit::FieldKind::Bool, boolWidget);
    registerFieldWidget(Shit::FieldKind::Int32, int32Widget);
    registerFieldWidget(Shit::FieldKind::Int64, wideIntWidget);
    registerFieldWidget(Shit::FieldKind::UInt32, wideIntWidget);
    registerFieldWidget(Shit::FieldKind::UInt64, wideIntWidget);
    registerFieldWidget(Shit::FieldKind::Float, floatingWidget);
    registerFieldWidget(Shit::FieldKind::Double, floatingWidget);
    registerFieldWidget(Shit::FieldKind::String, stringWidget);
    // 资产引用的载荷就是路径字符串，控件完全复用 stringWidget——它内部读
    // `FieldMeta::assetType` 决定浏览过滤/拖放后缀。注册表让"新增一种 kind"
    // 变成一行，而不用改检查器（这正是 1.8 的目的）。
    registerFieldWidget(Shit::FieldKind::AssetRef, stringWidget);
    registerFieldWidget(Shit::FieldKind::Vector2, vector2Widget);
    registerFieldWidget(Shit::FieldKind::Color, colorWidget);
    registerFieldWidget(Shit::FieldKind::Rect, rectWidget);
    registerFieldWidget(Shit::FieldKind::Enum, enumWidget);
    registerFieldWidget(Shit::FieldKind::ComponentRef, componentRefWidget);
    // 容器：只读摘要（真正可编辑的列表 UI 属后续阶段，见 containerWidget 注释）
    registerFieldWidget(Shit::FieldKind::Container, containerWidget);
    registerFieldWidget(Shit::FieldKind::Unknown, placeholderWidget);
}
