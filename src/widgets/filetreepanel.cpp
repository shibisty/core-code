#include "filetreepanel.h"

#include <QTreeView>
#include <QStandardItemModel>
#include <QVBoxLayout>
#include <QMessageBox>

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
    buildRoot();
    m_tree->expand(m_model->indexFromItem(m_model->item(0)));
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
