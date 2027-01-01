#include "assetsdock.h"

#include "spriteeditordialog.h"

#include <nlohmann/json.hpp>

#include <QAction>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QTreeView>
#include <QVBoxLayout>

#include <fstream>

namespace {

/// 引擎可用素材的文件后缀白名单
const QStringList &allowedSuffixes()
{
    // "cs" 也列进来：C# 脚本是项目资产的一部分，用户该能在资源面板里看到
    // 并双击打开（P35 / Phase 3.4）。不列的话脚本文件在面板里完全不可见，
    // 而它们恰恰是最常改的东西。
    static const QStringList kAllowed = { "png", "jpg", "jpeg", "bmp", "wav", "ttf", "otf",
                                          "scene", "prefab", "anim", "sprite", "cs" };
    return kAllowed;
}

bool isAllowedAsset(const QString &path)
{
    return allowedSuffixes().contains(QFileInfo(path).suffix().toLower());
}

bool isImageAsset(const QString &path)
{
    static const QStringList kImages = { "png", "jpg", "jpeg", "bmp" };
    return kImages.contains(QFileInfo(path).suffix().toLower());
}

/// 生成目录（Unity 里不可见的基础设施目录）——不在资源窗口中显示
bool isInfraDir(const QString &name)
{
    static const QStringList kInfra = { ".shitengine", "bin", "build", ".git", ".vs", "CMakeFiles" };
    return kInfra.contains(name) || name.startsWith('.');
}

/// 目录是否要展示：排除隐藏点目录与基础设施目录
bool dirAcceptable(const QString &name)
{
    return !isInfraDir(name);
}

/// 手绘引擎文件类型图标：彩色圆角块 + 类型符号（OS 对 .scene/.anim 等私有后缀
/// 无关联程序，默认全是同一个白板文件图标）。按缓存键生成一次，多档尺寸供树/网格共用
QIcon typeIcon(const QString &cacheKey, const QColor &color, const QString &glyph)
{
    static QHash<QString, QIcon> cache;
    auto it = cache.find(cacheKey);
    if (it != cache.end()) return it.value();

    QIcon icon;
    for (int size : {16, 32, 56}) {   // 树默认小图标 / 高分屏 / 网格 iconSize(56)
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal pad = size * 0.08;
        QRectF r(pad, pad, size - 2 * pad, size - 2 * pad);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(r, size * 0.18, size * 0.18);
        QFont f = p.font();
        f.setPixelSize(size * 0.42);
        f.setBold(true);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(r, Qt::AlignCenter, glyph);
        p.end();
        icon.addPixmap(pm);
    }
    cache.insert(cacheKey, icon);
    return icon;
}

/// 引擎文件类型的专属图标（图片走缩略图路径，不在此列；未命中返回空 QIcon）
QIcon iconForSuffix(const QString &suffix)
{
    if (suffix == "scene")  return typeIcon("scene",  QColor(52, 120, 198), "SC");  // 场景：蓝
    if (suffix == "anim")   return typeIcon("anim",   QColor(230, 145, 56), "▶");   // 动画剪辑：橙
    if (suffix == "prefab") return typeIcon("prefab", QColor(64, 165, 175), "PB");  // 预置体：青
    if (suffix == "sprite") return typeIcon("sprite", QColor(150, 110, 200), "SP"); // 精灵表：紫
    if (suffix == "wav")    return typeIcon("wav",    QColor(90, 170, 90), "♪");    // 音频：绿
    if (suffix == "ttf" || suffix == "otf")
                            return typeIcon("font",   QColor(90, 100, 115), "A");   // 字体：灰蓝
    // C# 脚本（P35 / Phase 3.4）：紫罗兰色 + "C#" 字标 —— 与 sprite 的紫
    // 刻意不同色相（spite 是 150,110,200 偏蓝紫；脚本用 120,90,190 更深的靛），
    // 否则同一目录里两种资产看起来一样。
    if (suffix == "cs")     return typeIcon("cs",     QColor(120, 90, 190), "C#");
    return {};
}

/// 文件系统模型：图片文件返回缩略图（按 56×56 缩放并缓存），其余回落 OS 图标
class ThumbFileSystemModel : public QFileSystemModel
{
public:
    explicit ThumbFileSystemModel(QObject *parent = nullptr) : QFileSystemModel(parent) {}

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (role == Qt::DecorationRole && !isDir(index)) {
            const QString path = filePath(index);
            if (isImageAsset(path))
                return thumbFor(path);
            // 引擎私有类型（scene/anim/prefab/sprite/wav/ttf）→ 手绘类型图标，
            // 其余回落基类 OS 图标；树和网格共享本模型，一处生效双视图
            if (const QIcon icon = iconForSuffix(QFileInfo(path).suffix().toLower());
                !icon.isNull())
                return icon;
        }
        return QFileSystemModel::data(index, role);
    }

private:
    QIcon thumbFor(const QString &path) const
    {
        auto it = m_thumbs.find(path);
        if (it != m_thumbs.end())
            return it.value();
        const int size = 56;   // 网格图标尺寸（与 QListView iconSize 一致）
        QPixmap pm;
        QImage img(path);
        if (!img.isNull()) pm = QPixmap::fromImage(img.scaled(size, size, Qt::KeepAspectRatio, Qt::FastTransformation));
        QIcon icon = pm.isNull() ? QFileSystemModel::iconProvider()->icon(QFileInfo(path)) : QIcon(pm);
        m_thumbs.insert(path, icon);
        return icon;
    }

    mutable QHash<QString, QIcon> m_thumbs;
};

/// 树过滤：仅显示目录（隐藏点目录与基础设施目录）
class DirFilter : public QSortFilterProxyModel
{
public:
    explicit DirFilter(QObject *parent = nullptr) : QSortFilterProxyModel(parent) {}

protected:
    bool filterAcceptsRow(int row, const QModelIndex &srcParent) const override
    {
        const QModelIndex idx = sourceModel()->index(row, 0, srcParent);
        if (!idx.isValid()) return false;
        const auto *fs = qobject_cast<QFileSystemModel *>(sourceModel());
        if (!fs || !fs->isDir(idx)) return false;
        return dirAcceptable(idx.data(Qt::DisplayRole).toString());
    }
};

/// 网格过滤：目录（隐藏点目录与基础设施）+ 允许后缀文件
class AssetFilter : public QSortFilterProxyModel
{
public:
    explicit AssetFilter(QObject *parent = nullptr) : QSortFilterProxyModel(parent) {}

protected:
    bool filterAcceptsRow(int row, const QModelIndex &srcParent) const override
    {
        const QModelIndex idx = sourceModel()->index(row, 0, srcParent);
        if (!idx.isValid()) return false;
        const auto *fs = qobject_cast<QFileSystemModel *>(sourceModel());
        if (!fs) return false;
        if (fs->isDir(idx))
            return dirAcceptable(idx.data(Qt::DisplayRole).toString());
        return isAllowedAsset(fs->filePath(idx));
    }
};

} // namespace

AssetsDock::AssetsDock(QWidget *parent)
    : QWidget(parent)
{
    // 共享文件系统模型（右侧网格展示图片缩略图）
    m_model = new ThumbFileSystemModel(this);
    m_model->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Files);

    m_dirFilter = new DirFilter(this);
    m_dirFilter->setSourceModel(m_model);
    m_assetFilter = new AssetFilter(this);
    m_assetFilter->setSourceModel(m_model);

    // ── 左侧文件夹树（仅目录）──
    m_treeView = new QTreeView(this);
    m_treeView->setModel(m_dirFilter);
    m_treeView->setHeaderHidden(true);
    m_treeView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_treeView->setDragEnabled(true);
    m_treeView->setDragDropMode(QAbstractItemView::DragOnly);
    m_treeView->setDefaultDropAction(Qt::CopyAction);

    // ── 右侧文件网格（目录 + 素材文件混排，大图标）──
    m_gridView = new QListView(this);
    m_gridView->setModel(m_assetFilter);
    m_gridView->setViewMode(QListView::IconMode);
    m_gridView->setIconSize(QSize(56, 56));
    m_gridView->setGridSize(QSize(88, 92));
    m_gridView->setSpacing(4);
    m_gridView->setResizeMode(QListView::Adjust);
    m_gridView->setUniformItemSizes(true);
    m_gridView->setWordWrap(true);
    m_gridView->setSelectionMode(QAbstractItemView::SingleSelection);
    // 拖拽图片 / 预置到场景视口（QFileSystemModel 原生输出 text/uri-list）
    m_gridView->setDragEnabled(true);
    m_gridView->setDragDropMode(QAbstractItemView::DragOnly);
    m_gridView->setDefaultDropAction(Qt::CopyAction);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(m_treeView);
    splitter->addWidget(m_gridView);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({ 200, 500 });

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(splitter, 1);

    // 树选中目录 → 网格切换
    connect(m_treeView->selectionModel(), &QItemSelectionModel::currentChanged,
            this, [this](const QModelIndex &current, const QModelIndex &) {
                if (!current.isValid()) return;
                const QModelIndex src = m_dirFilter->mapToSource(current);
                if (m_model->isDir(src))
                    navigateTo(m_model->filePath(src));
            });

    // 网格双击：目录 → 进入并联动树；.scene/.prefab/.anim → 请求打开
    connect(m_gridView, &QListView::doubleClicked, this, &AssetsDock::onGridDoubleClicked);

    // 右键菜单（树 / 网格）——刷新 / 新建文件夹 / 重命名 / 删除 / 导入
    m_treeView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_gridView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_treeView, &QTreeView::customContextMenuRequested,
            this, &AssetsDock::showTreeContextMenu);
    connect(m_gridView, &QListView::customContextMenuRequested,
            this, &AssetsDock::showGridContextMenu);

    // 默认根目录：上次记忆 → 无则应用目录
    QSettings settings(QStringLiteral("ShitTeam"), QStringLiteral("ShitEngineEditor"));
    const QString last = settings.value("projectDir").toString();
    applyProjectDir(last.isEmpty() ? QCoreApplication::applicationDirPath() : last);
}

void AssetsDock::applyProjectDir(const QString &dir)
{
    const QString trimmed = dir.trimmed();
    if (trimmed.isEmpty() || !QDir(trimmed).exists()) return;

    m_projectDir = QDir(trimmed).absolutePath();
    m_model->setRootPath(m_projectDir);
    m_treeView->setRootIndex(m_dirFilter->mapFromSource(m_model->index(m_projectDir)));
    navigateTo(m_projectDir);

    QSettings settings(QStringLiteral("ShitTeam"), QStringLiteral("ShitEngineEditor"));
    settings.setValue("projectDir", m_projectDir);
}

void AssetsDock::navigateTo(const QString &dir)
{
    if (!QDir(dir).exists()) return;
    const QModelIndex srcIdx = m_model->index(dir);
    if (!srcIdx.isValid()) return;

    // 网格切到该目录
    m_gridView->setRootIndex(m_assetFilter->mapFromSource(srcIdx));
    m_gridView->scrollToTop();

    // 同步树：选中 + 展开到该目录（若树当前不是同一节点）
    const QModelIndex treeIdx = m_dirFilter->mapFromSource(srcIdx);
    if (m_treeView->selectionModel()->currentIndex() != treeIdx) {
        m_treeView->setCurrentIndex(treeIdx);
        m_treeView->scrollTo(treeIdx);
    }
    const QModelIndex parent = treeIdx.parent();
    if (parent.isValid()) m_treeView->expand(parent);
    m_treeView->expand(treeIdx);
}

void AssetsDock::onGridDoubleClicked(const QModelIndex &index)
{
    if (!index.isValid()) return;
    const QModelIndex src = m_assetFilter->mapToSource(index);
    const QString path = m_model->filePath(src);
    if (m_model->isDir(src)) {
        navigateTo(path);
        return;
    }
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QStringLiteral("scene"))
        emit sceneOpenRequested(path);
    else if (ext == QStringLiteral("prefab"))
        emit prefabOpenRequested(path);
    else if (ext == QStringLiteral("anim"))
        emit animOpenRequested(path);
    else if (ext == QStringLiteral("sprite"))
        emit spriteFileRequested(path);
    else if (ext == QStringLiteral("cs"))
        emit scriptOpenRequested(path);
}

// ═══════════════════════════════════════════════════════════════
// 资产文件操作（右键菜单）
// ═══════════════════════════════════════════════════════════════

QString AssetsDock::currentDir() const
{
    const QModelIndex srcRoot = m_assetFilter->mapToSource(m_gridView->rootIndex());
    return srcRoot.isValid() ? m_model->filePath(srcRoot) : m_model->rootPath();
}

bool AssetsDock::isCSharpScriptProject() const
{
    if (m_projectDir.isEmpty()) return false;
    const QDir scripts(m_projectDir + "/Scripts");
    return !scripts.entryList({ QStringLiteral("*.csproj") }, QDir::Files).isEmpty();
}

void AssetsDock::revealAndRefresh(const QString &filePath)
{
    refreshAll();
    if (filePath.isEmpty()) return;
    const QModelIndex src = m_model->index(filePath);
    if (!src.isValid()) return;
    navigateTo(QFileInfo(filePath).absolutePath());
    const QModelIndex proxy = m_assetFilter->mapFromSource(src);
    if (proxy.isValid()) {
        m_gridView->setCurrentIndex(proxy);
        m_gridView->scrollTo(proxy);
    }
}

void AssetsDock::refreshAll()
{
    // QFileSystemModel 自动监视目录变更，这里强制刷新过滤（新建/删除后立即反映）
    m_model->setRootPath(m_model->rootPath());
    m_dirFilter->invalidate();
    m_assetFilter->invalidate();
}

void AssetsDock::showTreeContextMenu(const QPoint &pos)
{
    // 树右键：以树当前选中目录（或网格当前目录）为基准
    const QModelIndex idx = m_treeView->indexAt(pos);
    QString base = m_projectDir;
    if (idx.isValid()) {
        const QModelIndex src = m_dirFilter->mapToSource(idx);
        if (m_model->isDir(src)) base = m_model->filePath(src);
    } else {
        base = currentDir();
    }

    auto *menu = new QMenu(this);
    menu->addAction(tr("刷新"), this, [this] { refreshAll(); });
    if (isCSharpScriptProject()) {
        menu->addAction(tr("新建 C# 脚本…"), this, [this, base] {
            emit newCSharpScriptRequested(base);
        });
    }
    menu->addAction(tr("新建文件夹…"), this, [this, base] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("新建文件夹"),
            tr("文件夹名称："), QLineEdit::Normal, QString(), &ok);
        if (!ok || name.trimmed().isEmpty()) return;
        const QString dir = base + "/" + name.trimmed();
        if (QDir().mkpath(dir)) {
            refreshAll();
            navigateTo(dir);
        } else {
            QMessageBox::warning(this, tr("新建文件夹"), tr("创建失败：\n%1").arg(dir));
        }
    });
    menu->addAction(tr("导入文件…"), this, [this, base] { importFilesInto(base); });
    menu->exec(m_treeView->viewport()->mapToGlobal(pos));
    delete menu;
}

void AssetsDock::showGridContextMenu(const QPoint &pos)
{
    const QModelIndex idx = m_gridView->indexAt(pos);
    const QModelIndex src = idx.isValid() ? m_assetFilter->mapToSource(idx) : QModelIndex();
    const bool isDir = src.isValid() && m_model->isDir(src);
    const bool haveItem = src.isValid();

    auto *menu = new QMenu(this);
    menu->addAction(tr("刷新"), this, [this] { refreshAll(); });
    if (isCSharpScriptProject()) {
        const QString targetDir = isDir ? m_model->filePath(src) : currentDir();
        menu->addAction(tr("新建 C# 脚本…"), this, [this, targetDir] {
            emit newCSharpScriptRequested(targetDir);
        });
    }
    menu->addAction(tr("新建文件夹…"), this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("新建文件夹"),
            tr("文件夹名称："), QLineEdit::Normal, QString(), &ok);
        if (!ok || name.trimmed().isEmpty()) return;
        const QString dir = currentDir() + "/" + name.trimmed();
        if (QDir().mkpath(dir)) {
            refreshAll();
            navigateTo(dir);
        } else {
            QMessageBox::warning(this, tr("新建文件夹"), tr("创建失败：\n%1").arg(dir));
        }
    });
    menu->addAction(tr("导入文件…"), this, [this] { importFilesInto(currentDir()); });

    if (haveItem && !isDir) {
        // 资产文件：重命名 / 删除（目录在树里操作；删除从网格也能做）
        menu->addSeparator();
        menu->addAction(tr("重命名…"), this, [this, src] { renameItem(src); });
        menu->addAction(tr("删除"), this, [this, src] { deleteItem(src); });

        const QString path = m_model->filePath(src);
        // C# 脚本 → 用项目设置的 IDE 打开
        if (QFileInfo(path).suffix().compare(QStringLiteral("cs"), Qt::CaseInsensitive) == 0) {
            menu->addSeparator();
            menu->addAction(tr("打开脚本（IDE）"), this, [this, path] {
                emit scriptOpenRequested(path);
            });
        }
        // 图片文件 → "定义为精灵表…"（生成 .sprite 元数据）
        if (isImageAsset(path)) {
            menu->addSeparator();
            menu->addAction(tr("定义为精灵表…"), this, [this, path] {
                SpriteEditorDialog dlg(path, this);
                if (dlg.exec() != QDialog::Accepted) return;
                const SpriteSheetParams p = dlg.params();
                // 生成 .sprite JSON（纹理路径相对于项目根）
                const QString texRel = m_projectDir.isEmpty()
                    ? path : QDir(m_projectDir).relativeFilePath(path);
                nlohmann::json j;
                j["texture"] = texRel.toStdString();
                j["rows"] = p.rows;
                j["cols"] = p.cols;
                j["frameWidth"] = p.frameWidth;
                j["frameHeight"] = p.frameHeight;
                j["margin"] = p.margin;
                j["spacing"] = p.spacing;
                const QString spritePath = QFileInfo(path).absolutePath() + "/"
                    + QFileInfo(path).baseName() + ".sprite";
                std::ofstream out(spritePath.toStdString());
                out << j.dump(4) << std::endl;
                if (!out.good()) {
                    QMessageBox::warning(this, tr("定义精灵表"), tr("保存失败：\n%1").arg(spritePath));
                }
                refreshAll();
            });
        }
    }

    menu->exec(m_gridView->viewport()->mapToGlobal(pos));
    delete menu;
}

void AssetsDock::renameItem(const QModelIndex &srcIdx)
{
    const QString path = m_model->filePath(srcIdx);
    bool ok = false;
    const QString newName = QInputDialog::getText(this, tr("重命名"),
        tr("新名称："), QLineEdit::Normal, QFileInfo(path).fileName(), &ok);
    if (!ok || newName.trimmed().isEmpty() || newName.trimmed() == QFileInfo(path).fileName())
        return;
    // QFileSystemModel::setData 执行真实文件系统重命名
    if (!m_model->setData(srcIdx, newName.trimmed()))
        QMessageBox::warning(this, tr("重命名"),
            tr("重命名失败：\n%1").arg(path));
    refreshAll();
}

void AssetsDock::deleteItem(const QModelIndex &srcIdx)
{
    const QString path = m_model->filePath(srcIdx);
    const bool isDir = m_model->isDir(srcIdx);
    if (QMessageBox::question(this, tr("删除"),
            isDir ? tr("删除文件夹及其全部内容？\n%1").arg(path)
                  : tr("删除文件？\n%1").arg(path),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    if (!m_model->remove(srcIdx))
        QMessageBox::warning(this, tr("删除"),
            tr("删除失败（文件可能被占用）：\n%1").arg(path));
    refreshAll();
}

void AssetsDock::importFilesInto(const QString &destDir)
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("导入资源"),
        m_projectDir, tr("素材文件 (*.png *.jpg *.jpeg *.bmp *.wav *.ttf *.otf *.scene *.prefab *.anim)"));
    if (files.isEmpty()) return;

    int copied = 0;
    for (const QString &f : files) {
        const QString target = destDir + "/" + QFileInfo(f).fileName();
        if (QFileInfo::exists(target)) {
            QMessageBox::warning(this, tr("导入资源"),
                tr("文件已存在，跳过：\n%1").arg(target));
            continue;
        }
        if (QFile::copy(f, target))
            ++copied;
    }
    refreshAll();
    if (copied > 0)
        navigateTo(destDir);   // 导入后定位到目标目录，新文件立即可见
}