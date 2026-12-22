#pragma once

#include "toolview.h"
#include "gitclient.h"
#include <QHash>
#include <QTimer>
#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTextBrowser;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

// Вкладка «Git»: список коммитов выбранной ветки, поиск, детали, файлы и
// diff. Навигация: ↑/↓ по списку, ◀/▶ (Alt+←/→) — по уже посещённым
// коммитам, ссылки на родителей в деталях. Только чтение.
class GitView : public ToolView
{
    Q_OBJECT
public:
    GitView(ToolHost *host, QWidget *parent = nullptr);

    QString toolId() const override { return QStringLiteral("git"); }
    QString toolTitle() const override;
    void connectionReset() override;
    void applyZoom(double factor) override;

    void refresh();

protected:
    void changeEvent(QEvent *e) override;
    void resizeEvent(QResizeEvent *e) override; // узкая боковая панель — раскладка в столбик
    void showEvent(QShowEvent *e) override;     // вкладку открыли после смены подключения — перечитать

private:
    void retranslate();
    void loadRefs();
    void resetAndLoad();
    void loadMore(std::function<void()> after = nullptr);
    QString currentRev(GitClient::LogQuery *q) const;
    void showCommit(const QString &hash);
    void selectHash(const QString &hash, bool fromHistory);
    void goToHash(const QString &hash, int attempts = 0);
    void navigate(int step);
    void updateNavButtons();
    void showFileDiff(QTreeWidgetItem *fileItem);
    void setStatus(const QString &text, bool error = false);

    ToolHost *m_host;
    GitClient *m_git;
    class GitChangesView *m_changes = nullptr;
    class QTabBar *m_pageBar = nullptr;       // Changes | History
    class QStackedWidget *m_pages = nullptr;

    QToolButton *m_back;
    QToolButton *m_fwd;
    QToolButton *m_reload;
    QComboBox *m_branch;
    QLineEdit *m_search;
    QLabel *m_status;
    QTreeWidget *m_list;
    QTextBrowser *m_info;
    QTreeWidget *m_files;
    QPlainTextEdit *m_diff;
    class QSplitter *m_bottomSplit = nullptr;
    class QHBoxLayout *m_bar = nullptr;
    class QHBoxLayout *m_bar2 = nullptr; // вторая строка: поиск, когда панель узкая
    int m_layoutMode = -1;
    bool m_needsRefresh = false; // 0 — широкая, 1 — средняя, 2 — узкая
    void applyResponsiveLayout();

    QVector<GitCommit> m_commits;
    QHash<QString, QTreeWidgetItem *> m_items;
    bool m_loading = false;
    bool m_exhausted = false;
    int m_gen = 0;      // поколение списка: устаревшие ответы отбрасываем
    int m_showGen = 0;  // то же для деталей коммита
    int m_diffGen = 0;  // и для diff
    QString m_curHash;

    QStringList m_history;
    int m_histPos = -1;
    bool m_navFlag = false; // следующий выбор — из истории, в неё не добавляем

    QTimer m_selTimer;
    QTimer m_searchTimer;
};
