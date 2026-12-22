#pragma once

#include "gitclient.h"

#include <QWidget>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QTimer;
class ToolHost;

// Изменения рабочей копии и запись в git: stage / unstage / discard,
// commit (и amend), ветки, pull / push / fetch. Команды идут через то же
// подключение инструментов, что и история, — по SSH выполняются на сервере.
class GitChangesView : public QWidget
{
    Q_OBJECT
public:
    GitChangesView(ToolHost *host, GitClient *git, QWidget *parent = nullptr);

    void reload();          // перечитать git status (рабочая папка — уже в GitClient)
    void clear(const QString &message = QString());
    int changeCount() const { return m_changeCount; }
    void setDiffFont(const QFont &f);

signals:
    void historyChanged();       // коммит, переключение ветки, pull — история другая
    void workingTreeChanged();   // файлы на диске поменялись (pull, checkout, discard)
    void countChanged(int n);    // для заголовка вкладки «Changes (n)»

protected:
    void showEvent(QShowEvent *e) override;
    void changeEvent(QEvent *e) override;
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    enum Group { Conflicts, Staged, Unstaged };
    void retranslate();
    void fill(const GitStatus &st);
    QList<QTreeWidgetItem *> selectedFiles(Group *group = nullptr) const;
    GitStatusEntry entryOf(QTreeWidgetItem *it) const;
    void showDiffFor(QTreeWidgetItem *it);
    void stageSelected();
    void unstageSelected();
    void discardSelected();
    void stageAll(Group g);
    void doCommit();
    void showBranchMenu();
    void newBranch();
    void runRemote(const QString &what, std::function<void(GitClient::TextDone)> op, bool changesHistory);
    void push();
    void pull(GitClient::PullMode mode);
    void showContextMenu(const QPoint &pos);
    void setBusy(const QString &text);
    void setStatus(const QString &text, bool error = false);
    void afterWrite(bool ok, const QString &err, bool changesHistory, bool changesFiles);
    void updateButtons();

    ToolHost *m_host;
    GitClient *m_git;
    GitStatus m_status;
    int m_changeCount = 0;
    int m_gen = 0;
    bool m_busy = false;

    QToolButton *m_branchBtn;
    QToolButton *m_pullBtn;
    QToolButton *m_pushBtn;
    QToolButton *m_fetchBtn;
    QPlainTextEdit *m_message;
    QCheckBox *m_amend;
    QPushButton *m_commitBtn;
    QTreeWidget *m_files;
    QToolButton *m_stageBtn;
    QToolButton *m_unstageBtn;
    QToolButton *m_discardBtn;
    QPlainTextEdit *m_diff;
    QLabel *m_statusLabel;
    QTimer *m_autoRefresh;
    bool m_messageIsInfo = false; // в строке состояния — «нет изменений», его можно заменять
};
