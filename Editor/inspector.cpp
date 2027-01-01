#include "inspector.h"

#include "assetpaths.h"
#include "componentmenu.h"
#include "systemmenu.h"
#include "dnd.h"
#include "pathfieldwidget.h"
#include "animatoreditorwidget.h"
#include "animatorwidget.h"

#include <ShitEngine.h>
#include <ShitEngine/Core/EngineContext.h>
#include <ShitEngine/Component/AnimationComponent.h>
#include <ShitEngine/Animation/Animator.h>
#include <ShitEngine/System/System.h>

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QUrl>
#include <QToolButton>
#include <QVBoxLayout>

#include <cstring>
#include <limits>
#include <typeindex>
#include <utility>

namespace {

using FieldMeta = Shit::FieldMeta;

/// 取字段的编辑元数据（meta 可多个，用第一个）；只读判定与文件拖放目标都用到
const FieldMeta* metaOf(const Shit::FieldInfo &field)
{
    return field.meta.empty() ? nullptr : &field.meta[0];
}
/// 组件标题：可拖拽（按住拖动到任意引用字段赋引用）
class ComponentHeaderLabel : public QLabel
{
public:
    ComponentHeaderLabel(const QString &text, const QByteArray &dragData, QWidget *parent)
        : QLabel(text, parent)
        , m_dragData(dragData)
    {
        setStyleSheet("font-weight:bold; color:#2a7ab1; margin-top:6px;");
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
            m_pressPos = event->pos();
        QLabel::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if ((event->buttons() & Qt::LeftButton)
            && (event->pos() - m_pressPos).manhattanLength() >= QApplication::startDragDistance()) {
            auto *drag = new QDrag(this);
            auto *mime = new QMimeData;
            mime->setData(QString::fromLatin1(kDndComponentRef), m_dragData);
            drag->setMimeData(mime);
            drag->exec(Qt::CopyAction);
        }
        QLabel::mouseMoveEvent(event);
    }

private:
    QPoint m_pressPos;
    QByteArray m_dragData;
};


} // namespace

Inspector::Inspector(QWidget *parent)
    : QWidget(parent)
    , m_tabs(new QTabWidget(this))
    , m_scroll(new QScrollArea(this))
    , m_content(new QWidget)
    , m_form(new QFormLayout(m_content))
    , m_systemScroll(new QScrollArea(this))
    , m_systemContent(new QWidget)
    , m_systemPageLayout(new QVBoxLayout(m_systemContent))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);

    // Phase 1.8：注册内置字段控件工厂（幂等）。放在构造函数里而不是静态初始化，
    // 因为工厂里构造 QWidget/连信号，必须在 QApplication 起来之后才安全。
    registerBuiltinFieldWidgets();

    layout->addWidget(m_tabs);
    m_tabs->setDocumentMode(true);

    // 文件拖到属性面板 → 自动填充匹配的路径字段（P31，拖拽悬停时虚线高亮）
    setAcceptDrops(true);
    setStyleSheet("Inspector[dropActive=\"true\"] { border: 2px dashed #7ac0ff; }");

    // 页 1「组件」：搜索框 + 对象属性（启用/名称/Tag）+ 各组件字段 + Add Component
    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(tr("搜索组件或字段…"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setStyleSheet(
        "QLineEdit { border: 1px solid #3a4a5a; border-radius: 3px;"
        "             background: #1c2430; color: #e0e8f0; padding: 3px 6px; }"
        "QLineEdit:focus { border-color: #7ac0ff; }");
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this] { applyFilter(); });

    auto *componentPage = new QWidget(this);
    auto *componentPageLayout = new QVBoxLayout(componentPage);
    componentPageLayout->setContentsMargins(0, 0, 0, 0);
    componentPageLayout->setSpacing(2);
    componentPageLayout->addWidget(m_searchEdit);
    componentPageLayout->addWidget(m_scroll);

    m_scroll->setWidget(m_content);
    m_scroll->setWidgetResizable(true);
    m_form->setContentsMargins(8, 8, 8, 8);
    m_form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    m_tabs->addTab(componentPage, tr("组件"));

    // 页 2「系统」：场景系统列表 + 系统属性（常驻，未选中对象也能查看/编辑）
    m_systemPageLayout->setContentsMargins(8, 8, 8, 8);
    m_systemPageLayout->setSpacing(2);
    m_systemScroll->setWidget(m_systemContent);
    m_systemScroll->setWidgetResizable(true);
    m_tabs->addTab(m_systemScroll, tr("系统"));

    clear();
}

void Inspector::clear()
{
    m_readbacks.clear();
    m_sections.clear();   // 组件行区间随表单重建失效
    m_object = nullptr;
    // 系统页常驻独立：此处只清组件页，不动 m_selectedSystemName / 系统面板
    while (m_form->rowCount() > 0)
        m_form->removeRow(0);

    auto *placeholder = new QLabel(tr("未选中对象\n\n选中场景中的对象后，\n在此编辑其组件属性。"), m_content);
    placeholder->setAlignment(Qt::AlignCenter);
    placeholder->setWordWrap(true);
    m_form->addRow(placeholder);
}

void Inspector::refresh()
{
    // 系统页刷新：比较签名，仅变化时重建。
    // 无条件检测（不依赖未选中态）——选中对象时系统列表也会变（如场景加载/撤销恢复了系统字段）
    if (m_scene) {
        std::string sig;
        for (const auto& name : m_scene->getRegisteredSystemTypeNames()) {
            auto* sys = m_scene->getSystem(name);
            if (!sys) continue;  // 系统可能在延迟移除队列中，跳过防空指针
            sig += name + ":" + std::to_string(sys->getPriority()) + ";";
        }
        if (sig != m_systemsSignature) {
            m_systemsSignature = sig;
            rebuildSystemPanel();
        }
    }
    for (auto &readback : m_readbacks)
        readback();
    for (auto &readback : m_systemReadbacks)
        readback();
}

void Inspector::setGameObject(Shit::GameObject *object)
{
    clear();
    m_object = object;
    m_componentCount = 0;
    m_fieldCount = 0;
    if (!object)
        return;

    // 组件标题之后继续添加行，故移除占位
    while (m_form->rowCount() > 0)
        m_form->removeRow(0);

    m_tabs->setCurrentWidget(m_scroll);   // 选中对象 → 自动切到组件页（系统页随时可手动切回）

    // Unity 风格：顶部对象属性区 —— [启用 ✓][名称编辑框]，下方 Tag 行。
    // 名称提交走撤销"重命名"（与树内 F2 等价，两处同步）；启用/Tag 走通用字段撤销
    auto *nameRow = new QWidget(m_content);
    auto *nameRowLayout = new QHBoxLayout(nameRow);
    nameRowLayout->setContentsMargins(0, 0, 0, 0);
    nameRowLayout->setSpacing(4);

    auto *activeCheck = new QCheckBox(nameRow);
    activeCheck->setChecked(m_object->isActive());
    activeCheck->setToolTip(tr("启用/禁用对象（失活不渲染、不更新行为/UI/物理，子对象随父级联）"));
    connect(activeCheck, &QCheckBox::toggled, this, [this](bool on) {
        emit fieldEdited();               // undo begin（须在修改前）
        m_object->setActive(on);
        emit fieldCommitted();             // undo commit
    });
    m_readbacks.push_back([this, activeCheck] {
        activeCheck->blockSignals(true);
        activeCheck->setChecked(m_object->isActive());
        activeCheck->blockSignals(false);
    });
    nameRowLayout->addWidget(activeCheck);

    auto *nameEdit = new QLineEdit(nameRow);
    nameEdit->setAlignment(Qt::AlignCenter);
    nameEdit->setStyleSheet(
        "QLineEdit { border: 1px solid #3a4a5a; border-radius: 3px; background: #1c2430;"
        "            color: #e0e8f0; font-size: 14px; font-weight: bold; padding: 5px; }"
        "QLineEdit:focus { border-color: #7ac0ff; }");
    connect(nameEdit, &QLineEdit::editingFinished, this, [this, nameEdit] {
        const std::string newName = nameEdit->text().trimmed().toStdString();
        if (newName.empty() || newName == m_object->getName()) {
            nameEdit->setText(QString::fromStdString(m_object->getName()));   // 空/未变 → 还原显示
            return;
        }
        emit fieldEdited();               // undo begin + dirty（须在修改前）
        m_object->setName(newName);
        emit objectRenamed();             // undo commit（标签"重命名"）
    });
    m_readbacks.push_back([this, nameEdit] {
        // 用户正在输入（有焦点未提交）时不回写：editingFinished 才提交，每帧 setText
        // 会把未提交的输入抹掉（输入一个字符 ~16ms 后被旧值覆盖，改名基本不可用）
        if (nameEdit->hasFocus()) return;
        // 播放中游戏逻辑改名 → 同步回显（blockSignals 防回显触发重命名提交）
        nameEdit->blockSignals(true);
        nameEdit->setText(QString::fromStdString(m_object->getName()));
        nameEdit->blockSignals(false);
    });
    nameRowLayout->addWidget(nameEdit, 1);
    m_form->addRow(nameRow);

    auto *tagEdit = new QLineEdit(QString::fromStdString(m_object->getTag()), m_content);
    tagEdit->setPlaceholderText(tr("Tag（如 player / enemy）"));
    tagEdit->setToolTip(tr("对象标签（用于分类查找，随场景保存）"));
    connect(tagEdit, &QLineEdit::editingFinished, this, [this, tagEdit] {
        const std::string newTag = tagEdit->text().toStdString();
        if (newTag == m_object->getTag()) return;
        emit fieldEdited();               // undo begin（须在修改前）
        m_object->setTag(newTag);
        emit fieldCommitted();             // undo commit
    });
    m_readbacks.push_back([this, tagEdit] {
        if (tagEdit->hasFocus()) return;   // 用户正在输入时不回写（同 nameEdit 守卫）
        tagEdit->blockSignals(true);
        tagEdit->setText(QString::fromStdString(m_object->getTag()));
        tagEdit->blockSignals(false);
    });
    m_form->addRow(tr("Tag"), tagEdit);

    auto *nameSep = new QFrame(m_content);
    nameSep->setFrameShape(QFrame::HLine);
    nameSep->setStyleSheet("color: #2a3540;");
    m_form->addRow(nameSep);

    object->forEachComponent([this](Shit::Component *component) {
        if (!component) return;

        const Shit::TypeInfo *typeInfo = component->getTypeInfo();
        if (!typeInfo)
            return; // 无反射元数据（如编辑器自定义 Behavior），跳过
        // 注意：不能因为 fields 为空就跳过——C# 脚本可以没有 [Export] 成员，
        // 它仍然是真实组件，必须显示标题栏/移除按钮（否则挂上去后在检查器里看不见）。

        ++m_componentCount;
        // 记录本组件渲染的表单行区间 + 搜索键（P34：按区间整块过滤）
        const int startRow = m_form->rowCount();
        QString searchKey = normalizeTypeName(typeInfo->name);
        // 组件头可拖拽（携带自身 uuid + 类型名，供引用字段拖入）
        QList<std::pair<quint64, QString>> refs;
        refs.append({ component->getUuid(), QString::fromStdString(typeInfo->name) });
        auto *title = new ComponentHeaderLabel(typeDisplayName(typeInfo),
                                               encodeComponentRefs(refs), m_content);
        title->setToolTip(QString::fromStdString(typeInfo->qualifiedName));

        // Unity 风格：组件头右侧「✕ 移除组件」（Transform 是引擎基础设施，不显示按钮）
        auto *row = new QWidget(m_content);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(0);
        rowLayout->addWidget(title, 1);
        if (normalizeTypeName(typeInfo->name) != "TransformComponent") {
            auto *removeBtn = new QToolButton(row);
            removeBtn->setText(tr("✕"));
            removeBtn->setToolTip(tr("移除组件"));
            removeBtn->setCursor(Qt::PointingHandCursor);
            removeBtn->setStyleSheet(
                "QToolButton { border: none; color: #7a8a9a; padding: 2px 6px; }"
                "QToolButton:hover { color: #ff6b6b; background: rgba(255, 80, 80, 0.12); }");
            rowLayout->addWidget(removeBtn);
            connect(removeBtn, &QToolButton::clicked, this,
                    [this, component] { removeComponentFromObject(component); });
        }
        m_form->addRow(row);

        // AnimationComponent 渲染入口控件——「打开 Animation 窗口」按钮，
        // 帧动画编辑统一收敛到 AnimationDock（跳过反射字段：m_clipsData 只读载体）
        if (normalizeTypeName(typeInfo->name) == "AnimationComponent") {
            auto *animator = new AnimatorEditorWidget(static_cast<Shit::AnimationComponent *>(component), m_content);
            // 包装成整行（不占 label 列）
            auto *animRow = new QWidget(m_content);
            auto *animLayout = new QVBoxLayout(animRow);
            animLayout->setContentsMargins(0, 0, 0, 0);
            animLayout->addWidget(animator);
            m_form->addRow(animRow);
            m_readbacks.push_back([animator] { animator->refresh(); });
            // 入口按钮 → 请求打开独立帧动画窗口
            connect(animator, &AnimatorEditorWidget::openEditorRequested, this,
                    &Inspector::openAnimationEditorRequested);
        }
        // Animator 渲染入口控件——「打开 Animator 窗口」按钮，编辑统一收敛到 AnimatorDock
        // （跳过反射字段：m_animatorData 序列化载体，避免与状态机编辑逻辑冲突）
        else if (normalizeTypeName(typeInfo->name) == "Animator") {
            auto *animator = new AnimatorWidget(static_cast<Shit::Animator *>(component), m_content);
            auto *animRow = new QWidget(m_content);
            auto *animLayout = new QVBoxLayout(animRow);
            animLayout->setContentsMargins(0, 0, 0, 0);
            animLayout->addWidget(animator);
            m_form->addRow(animRow);
            m_readbacks.push_back([animator] { animator->refresh(); });
            // 入口按钮 → 请求打开独立状态机窗口（状态机编辑统一收敛到 AnimatorDock）
            connect(animator, &AnimatorWidget::openEditorRequested, this,
                    &Inspector::openAnimatorEditorRequested);
        }
        else {
            FieldHost host;
            host.obj = component;
            host.sceneOwner = component;
            host.notifyChanged = [component](const std::string &n) { component->onFieldChanged(n); };
            host.onEditBegin = [this] { emit fieldEdited(); };
            host.onEditCommit = [this] { emit fieldCommitted(); };
            for (const Shit::FieldInfo &field : typeInfo->fields) {
                addFieldRow(field, host, m_form, m_readbacks);
                ++m_fieldCount;
            }
        }

        // 渲染属性（getter/setter 对）
        for (const auto &prop : typeInfo->properties) {
            addPropertyRow(prop, component);
            ++m_fieldCount;
        }

        for (const auto &f : typeInfo->fields)
            searchKey += " " + QString::fromStdString(f.name);
        m_sections.push_back({ startRow, m_form->rowCount() - 1, searchKey });
    });

    // Unity 风格 "Add Component"：组件列表底部的虚线按钮，点击弹出组件类型菜单
    auto *addBtn = new QPushButton(tr("Add Component"), m_content);
    addBtn->setCursor(Qt::PointingHandCursor);
    addBtn->setStyleSheet(
        "QPushButton { border: 1px dashed #5a6a7a; border-radius: 3px; color: #9ab0c4;"
        "              background: transparent; padding: 5px; }"
        "QPushButton:hover { border-color: #7ac0ff; color: #d0e4f5; background: rgba(122,192,255,0.08); }");
    auto *row = new QWidget(m_content);
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 4, 0, 0);
    rowLayout->addStretch(1);
    rowLayout->addWidget(addBtn);
    rowLayout->addStretch(1);
    m_form->addRow(row);
    connect(addBtn, &QPushButton::clicked, this, &Inspector::showAddComponentMenu);

    applyEditLock();   // 播放态编辑锁：重建后按当前播放状态重新禁用
}

void Inspector::setPlayMode(bool playing)
{
    m_playMode = playing;
    applyEditLock();
}

void Inspector::applyEditLock()
{
    // 两页内容分别统一递归禁用（含字段控件/移除按钮/Add Component/对象名栏/引用控件）；
    // QTabWidget 本体不禁用——播放态仍可切页查看运行时值（Unity 语义）。
    // 禁用控件仍可被回读刷新 setText/setValue（blockSignals 已防回环），运行时值实时可见
    if (m_content) m_content->setEnabled(!m_playMode);
    if (m_systemContent) m_systemContent->setEnabled(!m_playMode);
}

void Inspector::setScene(Shit::Scene *scene)
{
    // 同一场景的代数变化（对象增删/改名等）不影响系统列表，不重建系统页
    // （系统列表增删/优先级变化由 refresh() 的签名检测处理）
    if (m_scene == scene) return;
    m_scene = scene;
    m_systemsSignature.clear();
    m_selectedSystemName.clear();   // 场景已整体替换，旧展开的系统名不再有效
    rebuildSystemPanel();
}

// ═══════════════════════════════════════════════════════════════
// 文件拖到属性面板 → 自动填充匹配的路径字段（面板级兜底；
// 具体字段行上的 PathFieldWidget 接受更精确的字段级拖放）
// ═══════════════════════════════════════════════════════════════

bool Inspector::findFileDropTarget(const QString &filePath, Shit::Component **outComp,
                                   Shit::FieldInfo *outField) const
{
    if (!m_object) return false;
    if (m_playMode) return false;   // 播放态只读锁：不接受拖拽填充

    const QString ext = QFileInfo(filePath).suffix().toLower();
    // 全部已知资产后缀（用于"未知扩展 + 唯一候选"兜底判定）
    static const QStringList kAllKnown = {
        "png", "jpg", "jpeg", "bmp", "webp", "gif",
        "wav", "ogg", "mp3", "flac",
        "ttf", "otf", "ttc",
        "anim", "scene", "prefab",
    };

    std::vector<std::pair<Shit::Component *, const Shit::FieldInfo *>> stringFields;
    Shit::Component *hitComp = nullptr;
    const Shit::FieldInfo *hitField = nullptr;

    m_object->forEachComponent([&](Shit::Component *comp) {
        const Shit::TypeInfo *ti = comp->getTypeInfo();
        if (!ti) return;
        for (const auto &field : ti->fields) {
            // Phase 1.5：按 FieldKind 判定而不是比类型名——托管组件的 string 字段
            // 在 C++ 侧没有 "std::string" 这个拼写，但有 FieldKind::String。
            // Phase 1.7：资产引用字段（AssetRef）载荷同样是字符串，一并纳入。
            if (!Shit::IsStringLikeKind(field.effectiveKind())) continue;
            if (!field.write) continue;   // 写不了的字段（只读/无访问器）不接受拖放
            if (const FieldMeta *m = metaOf(field); m && m->readOnly) continue;
            stringFields.emplace_back(comp, &field);
            // 语义匹配：显式 assetType 优先（1.7），字段名关键字兜底
            PathFieldSpec spec;
            if (const FieldMeta *m = metaOf(field); m && m->assetType != Shit::AssetType::None)
                spec = pathSpecForAssetType(m->assetType);
            else
                spec = pathSpecForFieldName(field.name);
            if (spec.isPath && (spec.suffixes.isEmpty() || spec.suffixes.contains(ext))) {
                hitComp = comp;
                hitField = &field;
            }
        }
    });
    if (hitComp) {
        if (outComp) *outComp = hitComp;
        if (outField) *outField = *hitField;
        return true;
    }

    // 兜底：扩展名不在任何已知语义表 && 对象只有一个可写 string 字段 → 视为目标
    //（如自定义路径字段），避免拖入被静默拒绝
    if (!kAllKnown.contains(ext) && stringFields.size() == 1) {
        if (outComp) *outComp = stringFields[0].first;
        if (outField) *outField = *stringFields[0].second;
        return true;
    }
    return false;
}

void Inspector::setDropActive(bool on)
{
    if (m_dropActive == on) return;
    m_dropActive = on;
    setProperty("dropActive", on);
    style()->unpolish(this);
    style()->polish(this);
}

void Inspector::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile() && findFileDropTarget(url.toLocalFile(), nullptr, nullptr)) {
                event->acceptProposedAction();
                setDropActive(true);
                return;
            }
        }
    }
    QWidget::dragEnterEvent(event);
}

void Inspector::dragMoveEvent(QDragMoveEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile() && findFileDropTarget(url.toLocalFile(), nullptr, nullptr)) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    QWidget::dragMoveEvent(event);
}

void Inspector::dragLeaveEvent(QDragLeaveEvent *event)
{
    setDropActive(false);
    QWidget::dragLeaveEvent(event);
}

void Inspector::dropEvent(QDropEvent *event)
{
    setDropActive(false);
    if (!event->mimeData()->hasUrls()) {
        QWidget::dropEvent(event);
        return;
    }

    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QString path = QFileInfo(url.toLocalFile()).absoluteFilePath();
        Shit::Component *comp = nullptr;
        Shit::FieldInfo field;
        if (!findFileDropTarget(path, &comp, &field)) continue;

        // 与检查器其他编辑一致：先撤销 begin，写回规范化（项目内相对）路径，再提交。
        // 写值走统一入口（Phase 1.5），不再 reinterpret_cast<std::string*> 直写内存。
        emit fieldEdited();
        if (!field.WriteValue(comp, Shit::FieldValue::MakeString(
                                       AssetPaths::toRelative(path).toStdString()))) {
            // 字段不可写（无访问器）：撤销事务作废，不改任何状态
            ST_WARN("[Inspector] 文件拖入失败：字段不可写 {}.{}",
                    comp->getOwner() ? comp->getOwner()->getName() : "?", field.name);
            continue;
        }
        comp->onFieldChanged(field.name);
        emit fieldCommitted();

        refresh();   // 回读更新对应控件显示
        ST_INFO("[Inspector] 文件拖入 {} -> {}.{}",
                AssetPaths::toRelative(path).toStdString(),
                comp->getOwner() ? comp->getOwner()->getName() : "?", field.name);
        event->acceptProposedAction();
        return;
    }
    QWidget::dropEvent(event);
}

void Inspector::applyFilter()
{
    const QString text = m_searchEdit->text().trimmed();

    // 按组件区间显隐：行上的 label/field/spanning 控件统一 setVisible。
    // 清空搜索框 = 全显（区间外行：对象属性区/Add Component 按钮始终显示）
    for (const auto &sec : m_sections) {
        const bool show = text.isEmpty() || sec.searchKey.contains(text, Qt::CaseInsensitive);
        for (int r = sec.startRow; r <= sec.endRow; ++r) {
            for (QFormLayout::ItemRole role : { QFormLayout::LabelRole,
                                                QFormLayout::FieldRole,
                                                QFormLayout::SpanningRole }) {
                if (auto *item = m_form->itemAt(r, role))
                    if (auto *w = item->widget())
                        w->setVisible(show);
            }
        }
    }
}

void Inspector::buildSceneSystemPanel()
{
    if (m_scenePanel) {
        m_scenePanel->deleteLater();
        m_scenePanel = nullptr;
    }
    m_systemFieldsContainer = nullptr;
    m_systemLayout = nullptr;

    m_scenePanel = new QWidget(m_systemContent);
    auto *outerLayout = new QVBoxLayout(m_scenePanel);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(4);

    auto *header = new QLabel(tr("场景系统"), m_scenePanel);
    header->setStyleSheet("font-weight: bold; font-size: 13px; color: #b0c4d8; padding: 4px 0;");
    outerLayout->addWidget(header);

    auto *sep = new QFrame(m_scenePanel);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet("color: #2a3540;");
    outerLayout->addWidget(sep);

    m_systemLayout = new QVBoxLayout();
    m_systemLayout->setSpacing(2);
    m_systemLayout->setContentsMargins(0, 0, 0, 0);

    // 每系统一行
    for (const auto& name : m_scene->getRegisteredSystemTypeNames()) {
        auto* sys = m_scene->getSystem(name);
        if (!sys) continue;

        auto *row = new QWidget(m_scenePanel);
        auto *hlay = new QHBoxLayout(row);
        hlay->setContentsMargins(2, 1, 2, 1);
        hlay->setSpacing(4);

        // 系统名（可点击选中展开字段编辑）
        auto *nameBtn = new QPushButton(QString::fromStdString(name), row);
        nameBtn->setFlat(true);
        nameBtn->setCursor(Qt::PointingHandCursor);
        nameBtn->setStyleSheet(
            "QPushButton { text-align: left; border: none; color: #b0c4d8; padding: 2px 4px; }"
            "QPushButton:hover { background: rgba(122,192,255,0.1); }");
        QString sysName = QString::fromStdString(name);
        connect(nameBtn, &QPushButton::clicked, this, [this, sysName] {
            m_selectedSystemName = (m_selectedSystemName == sysName) ? QString() : sysName;
            rebuildSystemPanel();
        });
        hlay->addWidget(nameBtn, 1);

        // 优先级 SpinBox
        auto *spin = new QSpinBox(row);
        spin->setRange(-1000, 1000);
        spin->setValue(sys->getPriority());
        spin->setFixedWidth(60);
        spin->setToolTip(tr("优先级（越小越先执行）"));
        std::string sysTypeName = name; // capture for lambda
        connect(spin, &QSpinBox::valueChanged, this, [this, sysTypeName](int v) {
            emit fieldEdited();  // undo begin
            setSystemPriority(sysTypeName, v);
            emit systemPriorityChanged();
        });
        hlay->addWidget(spin);

        // 移除按钮
        auto *removeBtn = new QPushButton(tr("✕"), row);
        removeBtn->setFixedWidth(24);
        removeBtn->setCursor(Qt::PointingHandCursor);
        removeBtn->setStyleSheet(
            "QPushButton { border: none; color: #7a8a9a; }"
            "QPushButton:hover { color: #ff6b6b; }");
        connect(removeBtn, &QPushButton::clicked, this, [this, sysTypeName] {
            emit fieldEdited();  // undo begin
            removeSystemFromScene(sysTypeName);
            emit systemRemoved();
        });
        hlay->addWidget(removeBtn);

        // 选中高亮
        if (m_selectedSystemName == QString::fromStdString(name)) {
            row->setStyleSheet("background: rgba(122,192,255,0.12);");
        }

        m_systemLayout->addWidget(row);
    }
    outerLayout->addLayout(m_systemLayout);

    // 选中系统的字段编辑
    if (!m_selectedSystemName.isEmpty()) {
        auto *sys = m_scene->getSystem(m_selectedSystemName.toStdString());
        if (sys) {
            auto *fieldsContainer = new QWidget(m_scenePanel);
            m_systemFieldsContainer = fieldsContainer;
            auto *fieldsFormLayout = new QFormLayout(fieldsContainer);
            m_systemFieldsForm = fieldsFormLayout;
            fieldsFormLayout->setContentsMargins(8, 2, 0, 2);
            fieldsFormLayout->setSpacing(2);

            auto *fieldHeader = new QLabel(tr("系统属性"), fieldsContainer);
            fieldHeader->setStyleSheet("font-size: 11px; color: #7a8a9a; padding: 2px 0;");
            fieldsFormLayout->addRow(fieldHeader);

            // System 不是 Component，没有 getTypeInfo() —— 按它自己的稳定 typeId 反查。
            // （System 没有托管对等物：托管脚本只能做组件，做不了系统，所以这里
            //  不存在"一个 C++ 类服务 N 个类型"的问题，按 typeId 查就够了。）
            const Shit::TypeInfo *ti = Shit::TypeRegistry::GetById(sys->getTypeId());
            if (ti) {
                for (const auto& field : ti->fields) {
                    addSystemFieldRow(field, sys);
                }
            }
            outerLayout->addWidget(fieldsContainer);
        }
    }

    // 添加系统按钮
    auto *addRow = new QWidget(m_scenePanel);
    auto *addLayout = new QHBoxLayout(addRow);
    addLayout->setContentsMargins(0, 4, 0, 0);
    addLayout->addStretch(1);
    auto *addBtn = new QPushButton(tr("添加系统"), addRow);
    addBtn->setCursor(Qt::PointingHandCursor);
    addBtn->setStyleSheet(
        "QPushButton { border: 1px dashed #3a4a5a; border-radius: 3px; color: #7a8a9a;"
        "              background: transparent; padding: 5px 12px; }"
        "QPushButton:hover { border-color: #7ac0ff; color: #d0e4f5; }");
    connect(addBtn, &QPushButton::clicked, this, &Inspector::showAddSystemMenu);
    addLayout->addWidget(addBtn);
    addLayout->addStretch(1);
    outerLayout->addWidget(addRow);

    outerLayout->addStretch(1);
    m_systemPageLayout->addWidget(m_scenePanel);
}

void Inspector::rebuildSystemPanel()
{
    if (!m_scene) return;
    if (m_scenePanel) {
        m_scenePanel->deleteLater();
        m_scenePanel = nullptr;
    }
    // 只清系统页回读（防 refresh 调用已删除控件的 lambda）；组件页 m_readbacks 不受影响
    m_systemReadbacks.clear();
    m_systemFieldsContainer = nullptr;
    m_systemLayout = nullptr;
    m_systemFieldsForm = nullptr;
    buildSceneSystemPanel();
    if (m_playMode) applyEditLock();
}

void Inspector::showAddSystemMenu()
{
    if (!m_scene) return;
    auto *menu = buildAddSystemMenu(this, m_scene,
        [this](const Shit::TypeInfo *type) {
            addSystemToScene(type);
        });
    menu->exec(QCursor::pos());
    delete menu;
}

void Inspector::addSystemToScene(const Shit::TypeInfo *type)
{
    if (!m_scene || !type) return;
    emit fieldEdited();  // undo begin
    m_scene->registerSystem(type->name);
    m_systemsSignature.clear();
    rebuildSystemPanel();
    emit systemAdded();
}

void Inspector::removeSystemFromScene(const std::string &typeName)
{
    if (!m_scene) return;
    m_scene->unregisterSystem(typeName);
    if (m_selectedSystemName == QString::fromStdString(typeName))
        m_selectedSystemName.clear();
    m_systemsSignature.clear();
    rebuildSystemPanel();
    // 注意：undo commit 由调用者（systemAdded/systemRemoved）负责
}

void Inspector::setSystemPriority(const std::string &typeName, int priority)
{
    if (!m_scene) return;
    m_scene->setSystemPriority(typeName, priority);
    m_systemsSignature.clear();
    // undo commit 由调用者（systemPriorityChanged 信号）负责
}

void Inspector::addSystemFieldRow(const Shit::FieldInfo &field, Shit::System *sys)
{
    // 系统字段与组件字段共用同一套控件（Phase 1.5 合并了此前两份逐行重复的实现）。
    // 系统没有场景归属，引用字段拿不到按 UUID 解析目标的上下文 → sceneOwner 留空。
    FieldHost host;
    host.obj = sys;
    host.sceneOwner = nullptr;
    host.notifyChanged = [sys](const std::string &n) { sys->onFieldChanged(n); };
    host.onEditBegin = [this] { emit fieldEdited(); };
    host.onEditCommit = [this] { emit fieldCommitted(); };
    addFieldRow(field, host, m_systemFieldsForm, m_systemReadbacks);
}

void Inspector::addFieldRow(const Shit::FieldInfo &field, const FieldHost &host,
                            QFormLayout *form, std::vector<std::function<void()>> &readbacks)
{
    if (!form || !host.obj) return;

    // 按值捕获：FieldInfo 自带访问器（std::function），复制一份比每次跨帧解引用
    // 类型表里的元素更稳（类型表在热重载时就地更新）。
    Shit::FieldInfo f = field;
    void *obj = host.obj;
    QWidget *parent = form->parentWidget();

    // 只读判定有两条来源，缺一不可：
    //   - 元数据 readOnly（编辑器显示语义，不决定是否落盘）；
    //   - 没有 write 访问器（无 setter 的属性 / 不透明类型）——这类字段**写不了**，
    //     渲染成可编辑控件只会让用户输入被静默丢弃。
    const FieldMeta *meta = metaOf(f);
    const bool readOnly = (meta && meta->readOnly) || !f.write;

    // ── 写值（统一入口）──────────────────────────────
    // onEditBegin 必须在写值之前：撤销栈的 before 快照要拍到改前状态。
    auto write = [f, obj, host](const Shit::FieldValue &v) {
        if (host.onEditBegin) host.onEditBegin();
        if (f.WriteValue(obj, v)) {
            if (host.notifyChanged) host.notifyChanged(f.name);
        }
    };

    // ── 读-改-写（复合值：Vector2 / Color / Rect / 将来的容器）──
    auto mutate = [f, obj, host](const std::function<void(Shit::FieldValue &)> &fn) {
        Shit::FieldValue v = f.ReadValue(obj);
        if (v.kind == Shit::FieldKind::Unknown) return;
        fn(v);
        if (host.onEditBegin) host.onEditBegin();
        if (f.WriteValue(obj, v)) {
            if (host.notifyChanged) host.notifyChanged(f.name);
        }
    };

    auto commit = [host] {
        if (host.onEditCommit) host.onEditCommit();
    };

    // ── 只读展示（值仍每帧回读：播放态运行值实时可见）──
    // 注意这只对"可读"的字段有意义；不可编解码的字段连读都不能读，走下面的占位分支。
    auto addReadOnlyLabel = [&] {
        auto *label = new QLabel(parent);
        auto refreshLabel = [label, f, obj] {
            const Shit::FieldValue v = f.ReadValue(obj);
            label->setText(v.kind == Shit::FieldKind::Unknown ? fieldPlaceholder(f)
                                                              : formatFieldValue(v));
        };
        refreshLabel();
        form->addRow(fieldDisplayName(f), label);
        readbacks.push_back(refreshLabel);
    };

    // ═══════════════════════════════════════════════════════
    // 注册表的 kind 判定与 `FieldCodec` 严格一致：`refType` 非空即按
    // `ComponentRef` 处理。`refType` 是扫描器显式标记的，比类型名/kind 推导可靠；
    // 手写 `FieldInfo`（只填 typeName）的引用字段也不会退化成"不可编解码"。
    // ═══════════════════════════════════════════════════════
    const Shit::FieldKind kind = f.isReference() ? Shit::FieldKind::ComponentRef
                                                 : f.effectiveKind();

    // 不可编解码的字段（指针 / SDL_FRect / Sprite / 容器…）
    // 只显示类型名占位，**绝不**尝试读值——按错误宽度读就是内存破坏。
    if (kind == Shit::FieldKind::Unknown) {
        form->addRow(fieldDisplayName(f), new QLabel(fieldPlaceholder(f), parent));
        return;
    }

    if (readOnly) {
        addReadOnlyLabel();
        return;
    }

    // ═══════════════════════════════════════════════════════
    // 按 kind 查控件工厂（Phase 1.8）。
    // 加一种 `FieldKind` 只需在 fieldwidgets.cpp 里注册一个工厂，
    // **不需要**回来改这里——这是 Unity `PropertyDrawer` 的等价物。
    // ═══════════════════════════════════════════════════════
    const FieldWidgetFactory *factory = fieldWidgetFactoryFor(kind);
    if (!factory) {
        // 未注册 kind 的兜底：占位，绝不按猜的宽度读值
        form->addRow(fieldDisplayName(f), new QLabel(fieldPlaceholder(f), parent));
        return;
    }

    FieldEditContext ctx;
    ctx.obj = obj;
    ctx.field = f;
    ctx.parent = parent;
    ctx.sceneOwner = host.sceneOwner;
    ctx.readOnly = readOnly;
    ctx.write = write;
    ctx.mutate = mutate;
    ctx.commit = commit;

    FieldWidgetResult result = (*factory)(ctx);
    if (!result.widget) {
        form->addRow(fieldDisplayName(f), new QLabel(fieldPlaceholder(f), parent));
        return;
    }
    form->addRow(fieldDisplayName(f), result.widget);
    if (result.readback) readbacks.push_back(std::move(result.readback));
}

// ═══════════════════════════════════════════════════════════════
// 属性渲染（getter/setter 对）
// ═══════════════════════════════════════════════════════════════

void Inspector::addPropertyRow(const Shit::PropertyInfo &prop, Shit::Component *obj)
{
    // Phase 1.5：把 getter/setter 包成一个**虚拟 FieldInfo**，复用字段编辑器。
    //
    // 为什么这样做而不是再写一套属性控件：属性与字段的编辑语义完全相同（同一个
    // `FieldKind`、同一套元数据、同一条撤销路径）。此前它们各有一份实现，
    // 结果是属性这边永远比字段少几种类型——`Vector2`/`Color`/枚举属性压根没有
    // 控件，只能显示 `<Type>`。代理之后，**属性自动获得字段的全部控件**，
    // 新增一种 FieldKind 时也不用改两处。
    if (!prop.getter || !obj) return;

    Shit::FieldInfo proxy;
    proxy.name = prop.name;
    proxy.typeName = prop.typeName;
    proxy.meta = prop.meta;
    proxy.kind = prop.kind;

    // getter 的契约是「返回指向线程局部槽位的指针」——访问器把它变成 FieldValue。
    // 槽位在下一次 getter 调用时就会被覆盖，所以必须**立即**转成 FieldValue
    // （按值持有），不能缓存那个指针。
    proxy.read = [prop](const void *o) -> Shit::FieldValue {
        if (!o) return Shit::FieldValue{};
        const void *slot = prop.getter(const_cast<void *>(o));
        if (!slot) return Shit::FieldValue{};
        return Shit::ReadRawValue(slot, prop.kind);
    };

    // setter 的契约是「接收指向真实类型对象的指针」：临时量由 WithRawValue 构造
    // （std::string 这类非平凡类型无法 memcpy 出来）。无 setter 的属性不装 write，
    // 字段编辑器据 `!f.write` 自动降级为只读展示。
    if (prop.setter) {
        proxy.write = [prop](void *o, const Shit::FieldValue &v) -> bool {
            if (!o) return false;
            return Shit::WithRawValue(prop.kind, v, [&prop, o](const void *p) {
                prop.setter(o, p);
            });
        };
    }

    FieldHost host;
    host.obj = obj;
    host.sceneOwner = obj;
    host.notifyChanged = [obj](const std::string &n) { obj->onFieldChanged(n); };
    host.onEditBegin = [this] { emit fieldEdited(); };
    host.onEditCommit = [this] { emit fieldCommitted(); };
    addFieldRow(proxy, host, m_form, m_readbacks);
}

void Inspector::showAddComponentMenu()
{
    if (!m_object) return;
    auto *menu = buildAddComponentMenu(this, m_object,
        [this](const Shit::TypeInfo *ti) { addComponentToObject(ti); });
    menu->exec(QCursor::pos());
    delete menu;
}

void Inspector::addComponentToObject(const Shit::TypeInfo *type)
{
    if (!type || !m_object) return;
    void *raw = type->Create();   // 反射工厂堆分配（菜单已过滤无工厂/抽象类型）
    if (!raw) return;
    auto *comp = static_cast<Shit::Component *>(raw);
    emit fieldEdited();           // undo begin + 会话 dirty（须在修改前；mainwindow 已连）
    m_object->addComponentInstance(comp);
    setGameObject(m_object);      // 重建表单显示新组件
    emit componentAdded();        // undo commit（标签"添加组件"）
}

void Inspector::removeComponentFromObject(Shit::Component *component)
{
    if (!component || !m_object) return;
    const Shit::TypeInfo *ti = component->getTypeInfo();
    if (!ti) return;   // 无反射元数据（不可达：组件头只对反射类型渲染）

    // 基础设施拒删（与场景树"scene_camera 拒删"同语义）：
    // TransformComponent 每个对象必有（渲染/物理/UI 依赖），Unity 同款不可移除；
    // scene_camera 的相机组件是场景视图编辑视点，移除后编辑 pass 失能。
    const QString typeName = normalizeTypeName(ti->name);
    if (typeName == "TransformComponent") {
        emit componentRemoveBlocked(tr("TransformComponent 是对象的基础组件，不能移除"));
        return;
    }
    if (m_object->getName() == "scene_camera" && typeName == "CameraComponent") {
        emit componentRemoveBlocked(tr("scene_camera 的相机组件是编辑器基础设施，不能移除"));
        return;
    }

    emit fieldEdited();   // undo begin + dirty（须在修改前）
    m_object->removeComponentById(ti->typeId);
    setGameObject(m_object);   // 重建表单；引用该组件的字段随即显示 None（uuid 索引已清）
    emit componentRemoved();   // undo commit（标签"移除组件"）
}
