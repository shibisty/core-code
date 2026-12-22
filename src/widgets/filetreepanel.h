#pragma once

#include <QWidget>
#include "filebackend.h"

class QTreeView;
class QStandardItemModel;
class QStandardItem;

// Роли для хранения метаданных в QStandardItem дерева файлов.
enum {
    RoleIsDir = Qt::UserRole + 1,
    RoleFullPath,
    RoleLoaded,  // для директорий: уже подгружено содержимое или нет (lazy load)
    RoleFileSize // для файлов: размер в байтах
};

// Отображение дерева файлов текущего бэкенда. Сама панель ничего не знает
// про то, что делать с открытым файлом (текстовый редактор / картинка /
// hex) — просто сообщает о действиях пользователя через сигналы, решение
// принимает MainWindow.
class FileTreePanel : public QWidget
{
    Q_OBJECT
public:
    explicit FileTreePanel(QWidget *parent = nullptr);

    void setBackend(FileBackend *backend, const QString &rootPath);
    void clear();
    void refresh();                                  // перечитать, сохранив раскрытые папки

    QStringList expandedPaths() const;
    void expandPaths(const QStringList &paths);      // раскрыть (и подгрузить) папки по путям

    QString selectedPath(bool *isDir = nullptr) const;
    void setEnabled(bool enabled); // скрывает/показывает содержимое, не путать с QWidget::setEnabled

signals:
    void fileActivated(const QString &path, qint64 sizeHint); // двойной клик по файлу
    void contextMenuRequestedFor(const QString &path, bool isDir, const QPoint &globalPos);
    void backendDisconnected(); // populateDir() обнаружил, что m_backend больше не подключён
    void renameRequested();                                          // F2
    void deleteRequested();                                          // Delete
    void filesDropped(const QStringList &localPaths, const QString &targetDir); // перетащили из системы — загрузить
    void moveRequested(const QString &from, const QString &targetDir);          // перетащили внутри дерева

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QStandardItem *findItem(const QString &path) const;
    QString dirAt(const QPoint &viewportPos) const;

private slots:
    void onExpanded(const QModelIndex &index);
    void onDoubleClicked(const QModelIndex &index);
    void onContextMenu(const QPoint &pos);

private:
    void populateDir(QStandardItem *parentItem, const QString &remotePath);
    void buildRoot();

    FileBackend *m_backend = nullptr;
    QString m_rootPath;
    QTreeView *m_tree;
    QStandardItemModel *m_model;
};
