#include "gitview.h"
#include "diffhighlighter.h"
#include <QTabBar>
#include <QStackedWidget>
#include <QSettings>
#include "gitchangesview.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QFontDatabase>
#include <QResizeEvent>
#include <QSplitter>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QSyntaxHighlighter>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

// Подсветка unified diff: полупрозрачные цвета читаются и на светлой, и на тёмной теме.

QString htmlEscape(const QString &s) { return s.toHtmlEscaped(); }

} // namespace

GitView::GitView(ToolHost *host, QWidget *parent) : ToolView(parent), m_host(host)
{
    m_git = new GitClient(host, this);

    m_back = new QToolButton(this);
    m_back->setText(QStringLiteral("◀"));
    m_back->setShortcut(QKeySequence(QStringLiteral("Alt+Left")));
    m_fwd = new QToolButton(this);
    m_fwd->setText(QStringLiteral("▶"));
    m_fwd->setShortcut(QKeySequence(QStringLiteral("Alt+Right")));
    m_reload = new QToolButton(this);
    m_reload->setText(QStringLiteral("⟳"));
    m_reload->setShortcut(QKeySequence(QStringLiteral("F5")));
    m_branch = new QComboBox(this);
    m_branch->setMinimumWidth(120);
    m_search = new QLineEdit(this);
    m_search->setClearButtonEnabled(true);
    m_status = new QLabel(this);

    auto *bar = new QHBoxLayout;
    m_bar = bar;
    m_bar2 = new QHBoxLayout;
    bar->addWidget(m_back);
    bar->addWidget(m_fwd);
    bar->addWidget(m_branch);
    bar->addWidget(m_search, 1);
    bar->addWidget(m_reload);

    m_list = new QTreeWidget(this);
    m_list->setColumnCount(4);
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setAlternatingRowColors(false);
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);

    m_info = new QTextBrowser(this);
    m_info->setOpenLinks(false);
    m_files = new QTreeWidget(this);
    m_files->setColumnCount(2);
    m_files->setRootIsDecorated(false);
    m_files->setHeaderHidden(true);
    m_files->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_files->header()->setStretchLastSection(true);

    m_diff = new QPlainTextEdit(this);
    m_diff->setReadOnly(true);
    m_diff->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_diff->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    new DiffHighlighter(m_diff->document());

    auto *left = new QSplitter(Qt::Vertical, this);
    left->addWidget(m_info);
    left->addWidget(m_files);
    left->setSizes({140, 160});
    auto *bottom = new QSplitter(Qt::Horizontal, this);
    m_bottomSplit = bottom;
    bottom->addWidget(left);
    bottom->addWidget(m_diff);
    bottom->setSizes({320, 680});
    auto *main = new QSplitter(Qt::Vertical, this);
    main->addWidget(m_list);
    main->addWidget(bottom);
    main->setSizes({320, 360});

    // История — вторая страница; первая — изменения рабочей копии (запись в git)
    auto *historyPage = new QWidget(this);
    auto *lay = new QVBoxLayout(historyPage);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addLayout(bar);
    lay->addLayout(m_bar2);
    lay->addWidget(main, 1);
    lay->addWidget(m_status);

    m_changes = new GitChangesView(host, m_git, this);
    m_pages = new QStackedWidget(this);
    m_pages->addWidget(m_changes);
    m_pages->addWidget(historyPage);
    m_pageBar = new QTabBar(this);
    m_pageBar->setDocumentMode(true);
    m_pageBar->setExpanding(false);
    m_pageBar->setDrawBase(false);
    m_pageBar->addTab(QString());
    m_pageBar->addTab(QString());
    const int page = QSettings().value(QStringLiteral("git/page"), 0).toInt();
    m_pageBar->setCurrentIndex(qBound(0, page, 1));
    m_pages->setCurrentIndex(m_pageBar->currentIndex());
    connect(m_pageBar, &QTabBar::currentChanged, this, [this](int i) {
        m_pages->setCurrentIndex(i);
        QSettings().setValue(QStringLiteral("git/page"), i);
    });
    connect(m_changes, &GitChangesView::countChanged, this, [this](int) { retranslate(); });
    connect(m_changes, &GitChangesView::historyChanged, this, [this] { loadRefs(); });
    connect(m_changes, &GitChangesView::workingTreeChanged, this, [this] { m_host->workingTreeChanged(); });

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(m_pageBar);
    outer->addWidget(m_pages, 1);

    m_selTimer.setSingleShot(true);
    m_selTimer.setInterval(120);
    m_searchTimer.setSingleShot(true);
    m_searchTimer.setInterval(450);

    connect(&m_selTimer, &QTimer::timeout, this, [this] {
        if (auto *it = m_list->currentItem())
            showCommit(it->data(0, Qt::UserRole).toString());
    });
    connect(&m_searchTimer, &QTimer::timeout, this, &GitView::resetAndLoad);
    connect(m_search, &QLineEdit::textChanged, this, [this] { m_searchTimer.start(); });
    connect(m_search, &QLineEdit::returnPressed, this, [this] { m_searchTimer.stop(); resetAndLoad(); });
    connect(m_branch, &QComboBox::currentIndexChanged, this, [this](int) { resetAndLoad(); });
    connect(m_reload, &QToolButton::clicked, this, &GitView::refresh);
    connect(m_back, &QToolButton::clicked, this, [this] { navigate(-1); });
    connect(m_fwd, &QToolButton::clicked, this, [this] { navigate(1); });
    connect(m_list, &QTreeWidget::currentItemChanged, this, [this] { m_selTimer.start(); });
    connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
        if (v >= m_list->verticalScrollBar()->maximum() - 2 && !m_loading && !m_exhausted)
            loadMore();
    });
    connect(m_info, &QTextBrowser::anchorClicked, this, [this](const QUrl &u) { goToHash(u.toString()); });
    connect(m_files, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *it) { showFileDiff(it); });

    retranslate();
    updateNavButtons();
    refresh();
}

QString GitView::toolTitle() const
{
    return QCoreApplication::translate("Tools", "Git");
}

void GitView::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslate();
    ToolView::changeEvent(e);
}

void GitView::retranslate()
{
    m_back->setToolTip(tr("Previous visited commit (Alt+Left)"));
    m_fwd->setToolTip(tr("Next visited commit (Alt+Right)"));
    m_reload->setToolTip(tr("Refresh (F5)"));
    m_search->setPlaceholderText(tr("Search message, @author or commit hash"));
    m_list->setHeaderLabels({tr("Commit"), tr("Author"), tr("Date"), tr("Hash")});
    if (m_pageBar) {
        const int n = m_changes ? m_changes->changeCount() : 0;
        m_pageBar->setTabText(0, n ? tr("Changes (%1)").arg(n) : tr("Changes"));
        m_pageBar->setTabText(1, tr("History"));
    }
}

void GitView::connectionReset()
{
    m_changes->clear();
    m_git->setWorkDir(QString());
    ++m_gen;
    ++m_showGen;
    m_loading = false;
    m_list->clear();
    m_items.clear();
    m_commits.clear();
    m_files->clear();
    m_info->clear();
    m_diff->clear();
    m_history.clear();
    m_histPos = -1;
    updateNavButtons();
    // Новое подключение (или переподключение): видна — перечитываем сразу, нет — при показе
    m_needsRefresh = true;
    if (isVisible())
        QTimer::singleShot(0, this, [this] {
            if (m_needsRefresh && isVisible()) {
                m_needsRefresh = false;
                refresh();
            }
        });
    else
        setStatus(tr("Connection changed — the history reloads when this tab is shown."));
}

void GitView::showEvent(QShowEvent *e)
{
    ToolView::showEvent(e);
    if (m_needsRefresh) {
        m_needsRefresh = false;
        QTimer::singleShot(0, this, &GitView::refresh);
    }
}

void GitView::setStatus(const QString &text, bool error)
{
    m_status->setText(error ? QStringLiteral("⚠ ") + text : text);
}

// ---- загрузка -------------------------------------------------------

void GitView::refresh()
{
    ++m_gen;
    m_git->setWorkDir(m_host->currentDirectory());
    setStatus(tr("Looking for repository…"));
    const int gen = m_gen;
    m_git->topLevel([this, gen](bool ok, const QString &err, const QString &top) {
        if (gen != m_gen)
            return;
        if (!ok) {
            m_changes->clear(m_git->workDir().isEmpty() ? err : tr("%1 — %2").arg(m_git->workDir(), err));
            m_list->clear();
            m_items.clear();
            m_commits.clear();
            m_files->clear();
            m_info->clear();
            m_diff->clear();
            setStatus(m_git->workDir().isEmpty() ? err : tr("%1 — %2").arg(m_git->workDir(), err), true);
            return;
        }
        m_git->setWorkDir(top);
        setStatus(tr("Repository: %1").arg(top));
        m_changes->reload();
        loadRefs();
    });
}

void GitView::loadRefs()
{
    const int gen = m_gen;
    m_git->refs([this, gen](bool ok, const QString &err, const QVector<GitRef> &refs) {
        if (gen != m_gen)
            return;
        if (!ok) {
            setStatus(err, true);
            return;
        }
        const QString prev = m_branch->currentData().toString();
        const bool hadPrev = m_branch->count() > 0;
        {
            QSignalBlocker b(m_branch);
            m_branch->clear();
            m_branch->addItem(tr("Current branch (HEAD)"), QString());
            m_branch->addItem(tr("All branches"), QStringLiteral("--all"));
            for (GitRef::Kind kind : {GitRef::Local, GitRef::Remote, GitRef::Tag}) {
                for (const GitRef &r : refs) {
                    if (r.kind != kind)
                        continue;
                    const QString prefix = kind == GitRef::Local ? QString()
                                         : kind == GitRef::Remote ? QStringLiteral("☁ ")
                                                                  : QStringLiteral("\U0001F3F7 ");
                    m_branch->addItem(prefix + r.name + (r.current ? QStringLiteral("  •") : QString()), r.name);
                }
            }
            if (hadPrev) {
                const int i = m_branch->findData(prev);
                if (i >= 0)
                    m_branch->setCurrentIndex(i);
            }
        }
        resetAndLoad();
    });
}

QString GitView::currentRev(GitClient::LogQuery *q) const
{
    // Поиск: "@имя" — автор; 7–40 hex-символов — переход к коммиту; иное — по сообщению
    const QString text = m_search->text().trimmed();
    q->rev = m_branch->currentData().toString();
    if (text.startsWith(QLatin1Char('@'))) {
        q->author = text.mid(1).trimmed();
    } else if (QRegularExpression(QStringLiteral("^[0-9a-fA-F]{7,40}$")).match(text).hasMatch()) {
        q->rev = text;
    } else {
        q->grep = text;
    }
    return q->rev;
}

void GitView::resetAndLoad()
{
    ++m_gen;
    m_list->clear();
    m_items.clear();
    m_commits.clear();
    m_exhausted = false;
    m_loading = false;
    loadMore();
}

void GitView::loadMore(std::function<void()> after)
{
    if (m_loading || m_exhausted) {
        if (after)
            after();
        return;
    }
    GitClient::LogQuery q;
    currentRev(&q);
    q.skip = m_commits.size();
    m_loading = true;
    const int gen = m_gen;
    m_git->log(q, [this, gen, after = std::move(after)](bool ok, const QString &err, const QVector<GitCommit> &cs) {
        if (gen != m_gen)
            return;
        m_loading = false;
        if (!ok) {
            setStatus(err, true);
            m_exhausted = true;
            return;
        }
        const bool first = m_commits.isEmpty();
        for (const GitCommit &c : cs) {
            m_commits.push_back(c);
            QString subject = c.subject;
            if (!c.refs.isEmpty())
                subject = QStringLiteral("(%1) %2").arg(c.refs, c.subject);
            auto *it = new QTreeWidgetItem(m_list);
            it->setText(0, subject);
            it->setText(1, c.author);
            it->setText(2, c.date.toString(QStringLiteral("yyyy-MM-dd HH:mm")));
            // В узкой панели автора и даты в столбцах нет — они в подсказке
            it->setToolTip(0, QStringLiteral("%1\n%2 \u00B7 %3").arg(subject, c.author, it->text(2)));
            it->setText(3, c.hash.left(8));
            it->setData(0, Qt::UserRole, c.hash);
            it->setToolTip(0, c.subject);
            m_items.insert(c.hash, it);
        }
        if (cs.size() < 300)
            m_exhausted = true;
        setStatus(tr("%1 commits%2").arg(m_commits.size()).arg(m_exhausted ? QString() : QStringLiteral("+")));
        if (first && !cs.isEmpty())
            m_list->setCurrentItem(m_list->topLevelItem(0));
        if (after)
            after();
    });
}

// ---- детали коммита ---------------------------------------------------

void GitView::showCommit(const QString &hash)
{
    if (hash.isEmpty())
        return;
    const bool fromHistory = m_navFlag;
    m_navFlag = false;
    if (!fromHistory && hash != m_curHash) {
        m_history = m_history.mid(0, m_histPos + 1);
        if (m_history.isEmpty() || m_history.last() != hash)
            m_history << hash;
        m_histPos = m_history.size() - 1;
    }
    m_curHash = hash;
    updateNavButtons();

    const int gen = ++m_showGen;
    ++m_diffGen;
    m_files->clear();
    m_diff->clear();

    GitCommit commit;
    for (const GitCommit &c : std::as_const(m_commits))
        if (c.hash == hash) { commit = c; break; }

    m_git->commitInfo(hash, [this, gen, hash, commit](bool ok, const QString &err, const QString &text) {
        if (gen != m_showGen)
            return;
        if (!ok) {
            m_info->setPlainText(err);
            return;
        }
        QString html = QStringLiteral("<b>%1</b>").arg(htmlEscape(hash));
        if (!commit.refs.isEmpty())
            html += QStringLiteral("<br>%1").arg(htmlEscape(commit.refs));
        if (!commit.parents.isEmpty()) {
            html += QStringLiteral("<br>") + tr("Parents:") + QLatin1Char(' ');
            QStringList links;
            for (const QString &p : commit.parents)
                links << QStringLiteral("<a href=\"%1\">%2</a>").arg(p, p.left(8));
            html += links.join(QStringLiteral(", "));
        }
        html += QStringLiteral("<pre style=\"font-family:inherit\">%1</pre>").arg(htmlEscape(text));
        m_info->setHtml(html);
    });

    m_git->changedFiles(hash, [this, gen, hash](bool ok, const QString &err, const QVector<GitFileChange> &files) {
        if (gen != m_showGen)
            return;
        if (!ok) {
            setStatus(err, true);
            return;
        }
        {
            QSignalBlocker b(m_files);
            m_files->clear();
            auto *all = new QTreeWidgetItem(m_files);
            all->setText(1, tr("All changes (%1 files)").arg(files.size()));
            for (const GitFileChange &f : files) {
                auto *it = new QTreeWidgetItem(m_files);
                it->setText(0, f.status);
                it->setText(1, f.oldPath.isEmpty() ? f.path : f.oldPath + QStringLiteral(" → ") + f.path);
                it->setData(0, Qt::UserRole, f.path);
                it->setData(0, Qt::UserRole + 1, f.oldPath);
            }
            m_files->setCurrentItem(all);
        }
        showFileDiff(m_files->currentItem());
    });
}

void GitView::showFileDiff(QTreeWidgetItem *it)
{
    if (!it || m_curHash.isEmpty())
        return;
    const QString hash = m_curHash;
    const int myGen = ++m_diffGen; // новый выбор файла отменяет прежний незавершённый diff
    m_git->diff(hash, it->data(0, Qt::UserRole).toString(), it->data(0, Qt::UserRole + 1).toString(),
                [this, myGen](bool ok, const QString &err, const QString &text) {
        if (myGen != m_diffGen)
            return;
        m_diff->setPlainText(ok ? text : err);
    });
}

// ---- навигация --------------------------------------------------------

void GitView::selectHash(const QString &hash, bool fromHistory)
{
    QTreeWidgetItem *it = m_items.value(hash);
    if (!it)
        return;
    if (it != m_list->currentItem())
        m_navFlag = fromHistory;
    else if (hash != m_curHash)
        showCommit(hash);
    m_list->setCurrentItem(it);
    m_list->scrollToItem(it, QAbstractItemView::PositionAtCenter);
}

void GitView::navigate(int step)
{
    // идём по истории, пропуская коммиты, которых нет в текущем списке
    for (int i = m_histPos + step; i >= 0 && i < m_history.size(); i += step) {
        if (m_items.contains(m_history.at(i))) {
            m_histPos = i;
            selectHash(m_history.at(i), true);
            updateNavButtons();
            return;
        }
    }
}

void GitView::goToHash(const QString &hash, int attempts)
{
    if (m_items.contains(hash)) {
        selectHash(hash, false);
        return;
    }
    if (m_exhausted || attempts > 30) {
        setStatus(tr("Commit %1 is not in the loaded list.").arg(hash.left(8)), true);
        return;
    }
    loadMore([this, hash, attempts] { goToHash(hash, attempts + 1); });
}

void GitView::updateNavButtons()
{
    bool canBack = false, canFwd = false;
    for (int i = m_histPos - 1; i >= 0 && !canBack; --i)
        canBack = m_items.contains(m_history.at(i));
    for (int i = m_histPos + 1; i < m_history.size() && !canFwd; ++i)
        canFwd = m_items.contains(m_history.at(i));
    m_back->setEnabled(canBack);
    m_fwd->setEnabled(canFwd);
}

void GitView::applyZoom(double factor)
{
    // Текст списков наследует шрифт области; у diff шрифт свой — моноширинный
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPointSizeF(qMax(5.0, f.pointSizeF() * factor));
    m_diff->setFont(f);
    m_changes->setDiffFont(f);
}

void GitView::resizeEvent(QResizeEvent *e)
{
    ToolView::resizeEvent(e);
    applyResponsiveLayout();
}

void GitView::applyResponsiveLayout()
{
    // Широко (вкладка в центре или раздвинутая панель) — как раньше: сведения
    // и файлы слева от diff. В боковой панели — всё друг под другом, а в
    // совсем узкой ещё и без столбцов автора и даты.
    const int w = width();
    const int mode = w >= 760 ? 0 : (w >= 480 ? 1 : 2);
    if (mode == m_layoutMode)
        return;
    m_layoutMode = mode;
    m_bottomSplit->setOrientation(mode == 0 ? Qt::Horizontal : Qt::Vertical);
    if (mode == 0)
        m_bottomSplit->setSizes({320, 680});
    else
        m_bottomSplit->setSizes({220, 420});
    // Поиск: в широкой — в одной строке с веткой, в узкой — отдельной строкой
    m_bar->removeWidget(m_search);
    m_bar2->removeWidget(m_search);
    if (mode == 0)
        m_bar->insertWidget(3, m_search, 1);
    else
        m_bar2->addWidget(m_search, 1);
    m_bar->setStretchFactor(m_branch, mode == 0 ? 0 : 1);
    m_list->setColumnHidden(1, mode == 2);
    m_list->setColumnHidden(2, mode == 2);
}
