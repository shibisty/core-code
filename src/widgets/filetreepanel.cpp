#include "filetreepanel.h"
#include <algorithm>
#include <functional>

#include <QTreeView>
#include <QStandardItemModel>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QUrl>

FileTreePanel::FileTreePanel(QWidget *parent) : QWidget(parent)
{
    m_model = new QStandardItemModel(this);
    m_model->setHorizontalHeaderLabels({tr("Files tree")});

    m_tree = new QTreeView(this);
    m_tree->setModel(m_model);
    m_tree->setHeaderHidden(false);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QTreeView::expanded, this, &FileTreePanel::onExpanded);
    connect(m_tree, &QTreeView::doubleClicked, this, &FileTreePanel::onDoubleClicked);
    connect(m_tree, &QTreeView::customContextMenuRequested, this, &FileTreePanel::onContextMenu);

    // Перетаскивание: файлы из системы — загрузка в папку; внутри дерева — перемещение
    m_tree->setDragEnabled(true);
    m_tree->setAcceptDrops(true);
    m_tree->viewport()->setAcceptDrops(true);
    m_tree->setDragDropMode(QAbstractItemView::DragDrop);
    m_tree->setDefaultDropAction(Qt::MoveAction);
    m_tree->setDropIndicatorShown(true);
    m_tree->viewport()->installEventFilter(this);
    m_tree->installEventFilter(this);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_tree);

    m_tree->setEnabled(false);
}

void FileTreePanel::setBackend(FileBackend *backend, const QString &rootPath)
{
    m_backend = backend;
    m_rootPath = rootPath;
    buildRoot();
    m_tree->setEnabled(true);
}

void FileTreePanel::clear()
{
    m_backend = nullptr;
    m_model->removeRows(0, m_model->rowCount());
    m_tree->setEnabled(false);
}

void FileTreePanel::setEnabled(bool enabled)
{
    m_tree->setEnabled(enabled);
}

void FileTreePanel::buildRoot()
{
    m_model->removeRows(0, m_model->rowCount());

    auto *rootItem = new QStandardItem(m_rootPath);
    rootItem->setEditable(false);
    rootItem->setData(true, RoleIsDir);
    rootItem->setData(m_rootPath, RoleFullPath);
    rootItem->setData(false, RoleLoaded);
    rootItem->appendRow(new QStandardItem("..."));
    m_model->appendRow(rootItem);
}

void FileTreePanel::refresh()
{
    const QStringList open = expandedPaths();
    buildRoot();
    m_tree->expand(m_model->indexFromItem(m_model->item(0)));
    expandPaths(open);
}

QStringList FileTreePanel::expandedPaths() const
{
    QStringList out;
    std::function<void(QStandardItem *)> walk = [&](QStandardItem *it) {
        if (!it || !m_tree->isExpanded(it->index()))
            return;
        out << it->data(RoleFullPath).toString();
        for (int i = 0; i < it->rowCount(); ++i)
            walk(it->child(i));
    };
    for (int i = 0; i < m_model->rowCount(); ++i)
        walk(m_model->item(i));
    return out;
}

QStandardItem *FileTreePanel::findItem(const QString &path) const
{
    std::function<QStandardItem *(QStandardItem *)> find = [&](QStandardItem *it) -> QStandardItem * {
        if (!it)
            return nullptr;
        const QString p = it->data(RoleFullPath).toString();
        if (p == path)
            return it;
        if (!p.isEmpty() && !path.startsWith(p)) // не та ветка
            return nullptr;
        for (int i = 0; i < it->rowCount(); ++i)
            if (QStandardItem *r = find(it->child(i)))
                return r;
        return nullptr;
    };
    for (int i = 0; i < m_model->rowCount(); ++i)
        if (QStandardItem *r = find(m_model->item(i)))
            return r;
    return nullptr;
}

void FileTreePanel::expandPaths(const QStringList &paths)
{
    QStringList sorted = paths;
    std::sort(sorted.begin(), sorted.end(), [](const QString &a, const QString &b) { return a.size() < b.size(); });
    for (const QString &p : std::as_const(sorted)) {
        if (QStandardItem *it = findItem(p))
            m_tree->expand(it->index()); // раскрытие подгружает папку (onExpanded)
    }
}

void FileTreePanel::populateDir(QStandardItem *parentItem, const QString &remotePath)
{
    parentItem->removeRows(0, parentItem->rowCount());

    if (!m_backend || !m_backend->isConnected()) {
        emit backendDisconnected();
        return;
    }

    QVector<FileEntry> entries;
    if (!m_backend->listDir(remotePath, entries)) {
        if (!m_backend->isConnected()) {
            emit backendDisconnected();
            return;
        }
        QMessageBox::warning(this, tr("Error"), m_backend->lastError());
        return;
    }

    for (const auto &e : entries) {
        auto *item = new QStandardItem(e.name);
        item->setEditable(false);
        item->setData(e.isDir, RoleIsDir);
        QString fullPath = remotePath;
        if (!fullPath.endsWith('/'))
            fullPath += '/';
        fullPath += e.name;
        item->setData(fullPath, RoleFullPath);
        if (!e.isDir)
            item->setData(e.size, RoleFileSize);

        if (e.isDir) {
            item->setData(false, RoleLoaded);
            item->appendRow(new QStandardItem("..."));
        }
        parentItem->appendRow(item);
    }

    parentItem->setData(true, RoleLoaded);
}

void FileTreePanel::onExpanded(const QModelIndex &index)
{
    auto *item = m_model->itemFromIndex(index);
    if (!item) return;
    if (item->data(RoleLoaded).toBool()) return;
    populateDir(item, item->data(RoleFullPath).toString());
}

void FileTreePanel::onDoubleClicked(const QModelIndex &index)
{
    auto *item = m_model->itemFromIndex(index);
    if (!item) return;
    if (item->data(RoleIsDir).toBool()) return;

    QString path = item->data(RoleFullPath).toString();
    qint64 sizeHint = item->data(RoleFileSize).toLongLong();
    emit fileActivated(path, sizeHint);
}

QString FileTreePanel::selectedPath(bool *isDir) const
{
    auto idx = m_tree->currentIndex();
    if (!idx.isValid()) {
        if (isDir) *isDir = false;
        return QString();
    }
    auto *item = m_model->itemFromIndex(idx);
    if (isDir) *isDir = item->data(RoleIsDir).toBool();
    return item->data(RoleFullPath).toString();
}

void FileTreePanel::onContextMenu(const QPoint &pos)
{
    if (!m_backend || !m_backend->isConnected())
        return;

    bool isDir = false;
    QString path = selectedPath(&isDir);
    emit contextMenuRequestedFor(path, isDir, m_tree->viewport()->mapToGlobal(pos));
}

QString FileTreePanel::dirAt(const QPoint &viewportPos) const
{
    const QModelIndex idx = m_tree->indexAt(viewportPos);
    QStandardItem *item = idx.isValid() ? m_model->itemFromIndex(idx) : m_model->item(0);
    if (!item)
        return m_rootPath;
    if (item->data(RoleIsDir).toBool() || !item->parent())
        return item->data(RoleFullPath).toString();
    return item->parent()->data(RoleFullPath).toString();
}

bool FileTreePanel::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_tree && e->type() == QEvent::KeyPress && m_backend && m_backend->isConnected()) {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (ke->key() == Qt::Key_F2) {
            emit renameRequested();
            return true;
        }
        if (ke->key() == Qt::Key_Delete) {
            emit deleteRequested();
            return true;
        }
    }
    if (o != m_tree->viewport() || !m_backend || !m_backend->isConnected())
        return QWidget::eventFilter(o, e);

    if (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove) {
        auto *de = static_cast<QDragMoveEvent *>(e);
        const bool internal = de->source() == m_tree;
        if (internal || de->mimeData()->hasUrls()) {
            de->setDropAction(internal ? Qt::MoveAction : Qt::CopyAction);
            de->accept();
            if (e->type() == QEvent::DragMove)
                QWidget::eventFilter(o, e); // автопрокрутка у края
            return true;
        }
        return false;
    }
    if (e->type() == QEvent::Drop) {
        auto *de = static_cast<QDropEvent *>(e);
        const QString target = dirAt(de->position().toPoint());
        if (de->source() == m_tree) {
            bool isDir = false;
            const QString from = selectedPath(&isDir);
            de->setDropAction(Qt::IgnoreAction); // модель дерева не трогаем — перемещение делает окно
            de->accept();
            if (!from.isEmpty() && from != m_rootPath)
                emit moveRequested(from, target);
            return true;
        }
        QStringList local;
        for (const QUrl &u : de->mimeData()->urls())
            if (u.isLocalFile())
                local << u.toLocalFile();
        de->acceptProposedAction();
        if (!local.isEmpty())
            emit filesDropped(local, target);
        return true;
    }
    return QWidget::eventFilter(o, e);
}
