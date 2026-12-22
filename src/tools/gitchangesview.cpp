#include "gitchangesview.h"

#include "diffhighlighter.h"
#include "toolview.h"

#include <QApplication>
#include <QCheckBox>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
// Итог команды git для строки состояния: без строк прогресса («Counting objects: 42%», «Rebasing (1/2)»)
QStringList summaryLines(const QString &out)
{
    QStringList lines;
    for (const QString &l : out.split(QRegularExpression(QStringLiteral("[\r\n]")), Qt::SkipEmptyParts)) {
        const QString t = l.trimmed();
        if (!t.isEmpty() && !t.contains(QLatin1Char('%')) && !t.startsWith(QLatin1String("Rebasing (")))
            lines << t;
    }
    return lines;
}

constexpr int kEntryRole = Qt::UserRole;      // индекс в m_status.entries
constexpr int kGroupRole = Qt::UserRole + 1;  // Group
constexpr int kIsGroupRole = Qt::UserRole + 2;

QColor statusColor(QChar c)
{
    switch (c.unicode()) {
    case 'M': return QColor(0xc7, 0x8a, 0x12);
    case 'A': case 'U': return QColor(0x2e, 0xa0, 0x43);
    case 'D': return QColor(0xd1, 0x34, 0x38);
    case 'R': case 'C': return QColor(0x3d, 0x7e, 0xd8);
    case '!': return QColor(0xd1, 0x34, 0x38);
    default: break;
    }
    return QColor();
}
}

GitChangesView::GitChangesView(ToolHost *host, GitClient *git, QWidget *parent)
    : QWidget(parent), m_host(host), m_git(git)
{
    // Ветка и обмен с сервером
    m_branchBtn = new QToolButton(this);
    m_branchBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_branchBtn->setPopupMode(QToolButton::InstantPopup);
    m_branchBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_branchBtn, &QToolButton::clicked, this, &GitChangesView::showBranchMenu);
    m_pullBtn = new QToolButton(this);
    m_pushBtn = new QToolButton(this);
    m_fetchBtn = new QToolButton(this);
    auto *top = new QHBoxLayout;
    top->setSpacing(4);
    top->addWidget(m_branchBtn, 1);
    top->addWidget(m_pullBtn);
    top->addWidget(m_pushBtn);
    top->addWidget(m_fetchBtn);
    connect(m_pullBtn, &QToolButton::clicked, this, [this] { pull(GitClient::PullMode::Default); });
    connect(m_pushBtn, &QToolButton::clicked, this, &GitChangesView::push);
    connect(m_fetchBtn, &QToolButton::clicked, this, [this] {
        runRemote(tr("Fetching\u2026"), [this](GitClient::TextDone d) { m_git->fetch(std::move(d)); }, true);
    });

    // Сообщение коммита
    m_message = new QPlainTextEdit(this);
    m_message->setTabChangesFocus(true);
    m_message->setMaximumHeight(QFontMetrics(font()).height() * 5);
    m_message->installEventFilter(this);
    m_amend = new QCheckBox(this);
    m_commitBtn = new QPushButton(this);
    auto *commitRow = new QHBoxLayout;
    commitRow->addWidget(m_amend);
    commitRow->addStretch(1);
    commitRow->addWidget(m_commitBtn);
    connect(m_commitBtn, &QPushButton::clicked, this, &GitChangesView::doCommit);
    connect(m_message, &QPlainTextEdit::textChanged, this, &GitChangesView::updateButtons);
    connect(m_amend, &QCheckBox::toggled, this, [this](bool on) {
        // Amend с пустым полем — подставить сообщение последнего коммита
        if (on && m_message->toPlainText().trimmed().isEmpty())
            m_git->lastCommitMessage([this](bool ok, const QString &, const QString &t) {
                if (ok && m_amend->isChecked() && m_message->toPlainText().trimmed().isEmpty())
                    m_message->setPlainText(t.trimmed());
            });
        updateButtons();
    });

    // Файлы
    m_files = new QTreeWidget(this);
    m_files->setColumnCount(2);
    m_files->setHeaderHidden(true);
    m_files->setRootIsDecorated(true);
    m_files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_files->setUniformRowHeights(true);
    m_files->header()->setStretchLastSection(false);
    m_files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_files->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_files->setContextMenuPolicy(Qt::CustomContextMenu);
    m_files->installEventFilter(this);
    connect(m_files, &QTreeWidget::customContextMenuRequested, this, &GitChangesView::showContextMenu);
    connect(m_files, &QTreeWidget::itemSelectionChanged, this, [this] {
        const auto sel = m_files->selectedItems();
        if (sel.size() == 1 && !sel.first()->data(0, kIsGroupRole).toBool())
            showDiffFor(sel.first());
        updateButtons();
    });
    connect(m_files, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        if (it->data(0, kIsGroupRole).toBool())
            return;
        const GitStatusEntry e = entryOf(it);
        if (e.work != QLatin1Char('D') && !(e.index == QLatin1Char('D') && e.work == QLatin1Char(' ')))
            m_host->openFileAt(m_git->workDir() + QLatin1Char('/') + e.path, 0);
    });

    m_stageBtn = new QToolButton(this);
    m_unstageBtn = new QToolButton(this);
    m_discardBtn = new QToolButton(this);
    auto *fileBtns = new QHBoxLayout;
    fileBtns->setSpacing(4);
    fileBtns->addWidget(m_stageBtn);
    fileBtns->addWidget(m_unstageBtn);
    fileBtns->addWidget(m_discardBtn);
    fileBtns->addStretch(1);
    connect(m_stageBtn, &QToolButton::clicked, this, &GitChangesView::stageSelected);
    connect(m_unstageBtn, &QToolButton::clicked, this, &GitChangesView::unstageSelected);
    connect(m_discardBtn, &QToolButton::clicked, this, &GitChangesView::discardSelected);

    m_diff = new QPlainTextEdit(this);
    m_diff->setReadOnly(true);
    m_diff->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_diff->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    new DiffHighlighter(m_diff->document());

    auto *filesBox = new QWidget(this);
    auto *fl = new QVBoxLayout(filesBox);
    fl->setContentsMargins(0, 0, 0, 0);
    fl->addLayout(fileBtns);
    fl->addWidget(m_files, 1);
    auto *split = new QSplitter(Qt::Vertical, this);
    split->addWidget(filesBox);
    split->addWidget(m_diff);
    split->setSizes({300, 300});

    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addLayout(top);
    lay->addWidget(m_message);
    lay->addLayout(commitRow);
    lay->addWidget(split, 1);
    lay->addWidget(m_statusLabel);

    // Пока страница видна — перечитываем status (правки из редактора, терминала, Claude)
    m_autoRefresh = new QTimer(this);
    m_autoRefresh->setInterval(4000);
    connect(m_autoRefresh, &QTimer::timeout, this, [this] {
        if (isVisible() && !m_busy && window()->isActiveWindow() && !m_git->workDir().isEmpty())
            reload();
    });
    m_autoRefresh->start();

    retranslate();
    updateButtons();
}

void GitChangesView::retranslate()
{
    m_pullBtn->setText(tr("Pull"));
    m_pullBtn->setToolTip(tr("git pull — get new commits from the remote"));
    m_pushBtn->setText(tr("Push"));
    m_pushBtn->setToolTip(tr("git push — send your commits to the remote"));
    m_fetchBtn->setText(tr("Fetch"));
    m_fetchBtn->setToolTip(tr("git fetch --all — check the remote without changing your files"));
    m_message->setPlaceholderText(tr("Commit message (Ctrl+Enter to commit)"));
    m_amend->setText(tr("Amend last commit"));
    m_commitBtn->setText(tr("Commit"));
    m_stageBtn->setText(tr("Stage"));
    m_stageBtn->setToolTip(tr("Add the selected files to the next commit (Space)"));
    m_unstageBtn->setText(tr("Unstage"));
    m_unstageBtn->setToolTip(tr("Remove the selected files from the next commit (Space)"));
    m_discardBtn->setText(tr("Discard\u2026"));
    m_discardBtn->setToolTip(tr("Throw away changes in the selected files (Delete)"));
    fill(m_status);
}

void GitChangesView::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslate();
    QWidget::changeEvent(e);
}

void GitChangesView::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    if (!m_git->workDir().isEmpty())
        reload();
}

bool GitChangesView::eventFilter(QObject *obj, QEvent *e)
{
    if (e->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (obj == m_message && (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)
            && (ke->modifiers() & Qt::ControlModifier)) {
            doCommit();
            return true;
        }
        if (obj == m_files) {
            if (ke->key() == Qt::Key_Space) {
                Group g = Unstaged;
                selectedFiles(&g);
                if (g == Staged)
                    unstageSelected();
                else
                    stageSelected();
                return true;
            }
            if (ke->key() == Qt::Key_Delete) {
                discardSelected();
                return true;
            }
        }
    }
    return QWidget::eventFilter(obj, e);
}

void GitChangesView::setDiffFont(const QFont &f)
{
    m_diff->setFont(f);
}

void GitChangesView::setStatus(const QString &text, bool error)
{
    m_messageIsInfo = false;
    m_statusLabel->setText(error ? QStringLiteral("\u26A0 ") + text : text);
    m_statusLabel->setStyleSheet(error ? QStringLiteral("color:#d13438;") : QString());
}

void GitChangesView::setBusy(const QString &text)
{
    m_busy = !text.isEmpty();
    if (m_busy)
        setStatus(text);
    updateButtons();
}

void GitChangesView::clear(const QString &message)
{
    ++m_gen;
    m_status = GitStatus();
    m_files->clear();
    m_diff->clear();
    m_changeCount = 0;
    emit countChanged(0);
    m_branchBtn->setText(QString());
    setStatus(message);
    updateButtons();
}

void GitChangesView::reload()
{
    const int gen = ++m_gen;
    m_git->status([this, gen](bool ok, const QString &err, const GitStatus &st) {
        if (gen != m_gen)
            return;
        if (!ok) {
            clear();
            setStatus(err, true);
            return;
        }
        fill(st);
    });
}

void GitChangesView::fill(const GitStatus &st)
{
    // Запомнить выделение и раскрытие, чтобы автообновление не сбивало работу
    QStringList selected;
    for (QTreeWidgetItem *it : m_files->selectedItems())
        if (!it->data(0, kIsGroupRole).toBool())
            selected << QString::number(it->data(0, kGroupRole).toInt()) + QLatin1Char(':') + entryOf(it).path;
    const bool hadFocus = m_files->hasFocus();

    m_status = st;
    m_files->clear();
    QTreeWidgetItem *groups[3] = {nullptr, nullptr, nullptr};
    const QString titles[3] = {tr("Merge Conflicts"), tr("Staged Changes"), tr("Changes")};
    int counts[3] = {0, 0, 0};
    auto addItem = [&](Group g, int idx, QChar code) {
        if (!groups[g]) {
            groups[g] = new QTreeWidgetItem;
            groups[g]->setData(0, kIsGroupRole, true);
            groups[g]->setData(0, kGroupRole, int(g));
            QFont f = groups[g]->font(0);
            f.setBold(true);
            groups[g]->setFont(0, f);
        }
        const GitStatusEntry &e = st.entries[idx];
        auto *it = new QTreeWidgetItem(groups[g]);
        const int slash = e.path.lastIndexOf(QLatin1Char('/'));
        const QString name = slash >= 0 ? e.path.mid(slash + 1) : e.path;
        const QString dir = slash >= 0 ? e.path.left(slash) : QString();
        it->setText(0, dir.isEmpty() ? name : name + QStringLiteral("  \u2014 ") + dir);
        it->setToolTip(0, e.oldPath.isEmpty() ? e.path : e.oldPath + QStringLiteral(" \u2192 ") + e.path);
        it->setText(1, QString(code));
        it->setForeground(1, statusColor(code));
        it->setTextAlignment(1, Qt::AlignCenter);
        it->setData(0, kEntryRole, idx);
        it->setData(0, kGroupRole, int(g));
        ++counts[g];
        if (selected.contains(QString::number(int(g)) + QLatin1Char(':') + e.path))
            it->setSelected(true);
    };
    for (int i = 0; i < st.entries.size(); ++i) {
        const GitStatusEntry &e = st.entries[i];
        if (e.conflicted()) {
            addItem(Conflicts, i, QLatin1Char('!'));
            continue;
        }
        if (e.staged())
            addItem(Staged, i, e.index);
        if (e.unstaged())
            addItem(Unstaged, i, e.untracked() ? QChar(QLatin1Char('U')) : e.work);
    }
    for (int g = 0; g < 3; ++g) {
        if (!groups[g])
            continue;
        groups[g]->setText(0, QStringLiteral("%1 (%2)").arg(titles[g]).arg(counts[g]));
        m_files->addTopLevelItem(groups[g]);
        groups[g]->setExpanded(true);
        groups[g]->setFirstColumnSpanned(false);
    }
    // Сообщение об итоге команды (ошибка git, «pushed») не стираем автообновлением
    if (st.entries.isEmpty() && !st.branch.isEmpty() && (m_statusLabel->text().isEmpty() || m_messageIsInfo)) {
        setStatus(tr("No changes \u2014 the working copy matches the last commit."));
        m_messageIsInfo = true;
    } else if (!st.entries.isEmpty() && m_messageIsInfo) {
        setStatus(QString());
    }
    if (m_files->selectedItems().isEmpty())
        m_diff->clear(); // выбранного файла больше нет в списке
    if (hadFocus)
        m_files->setFocus();

    m_changeCount = int(st.entries.size());
    emit countChanged(m_changeCount);

    // Ветка: имя, отставание/опережение
    QString b = st.detached ? tr("detached HEAD") : st.branch;
    if (!b.isEmpty()) {
        b = QStringLiteral("\u2387 ") + b;
        if (st.ahead)
            b += QStringLiteral("  \u2191%1").arg(st.ahead);
        if (st.behind)
            b += QStringLiteral("  \u2193%1").arg(st.behind);
    }
    m_branchBtn->setText(b);
    m_branchBtn->setToolTip(st.upstream.isEmpty()
        ? tr("Branch %1 (no upstream). Click to switch or create a branch.").arg(st.branch)
        : tr("Branch %1 tracking %2: %3 to push, %4 to pull. Click to switch or create a branch.")
              .arg(st.branch, st.upstream).arg(st.ahead).arg(st.behind));
    m_pushBtn->setText(st.ahead ? tr("Push %1").arg(st.ahead) : tr("Push"));
    m_pullBtn->setText(st.behind ? tr("Pull %1").arg(st.behind) : tr("Pull"));
    updateButtons();
}

GitStatusEntry GitChangesView::entryOf(QTreeWidgetItem *it) const
{
    const int i = it->data(0, kEntryRole).toInt();
    return (i >= 0 && i < m_status.entries.size()) ? m_status.entries[i] : GitStatusEntry();
}

QList<QTreeWidgetItem *> GitChangesView::selectedFiles(Group *group) const
{
    // Выделена группа — значит, все её файлы
    QList<QTreeWidgetItem *> out;
    for (QTreeWidgetItem *it : m_files->selectedItems()) {
        if (it->data(0, kIsGroupRole).toBool()) {
            for (int i = 0; i < it->childCount(); ++i)
                if (!out.contains(it->child(i)))
                    out << it->child(i);
        } else if (!out.contains(it)) {
            out << it;
        }
    }
    if (group && !out.isEmpty())
        *group = Group(out.first()->data(0, kGroupRole).toInt());
    return out;
}

void GitChangesView::showDiffFor(QTreeWidgetItem *it)
{
    const GitStatusEntry e = entryOf(it);
    const bool staged = Group(it->data(0, kGroupRole).toInt()) == Staged;
    const int gen = m_gen;
    m_git->workingDiff(e, staged, [this, gen](bool ok, const QString &err, const QString &text) {
        if (gen != m_gen)
            return;
        m_diff->setPlainText(ok ? (text.isEmpty() ? tr("(no textual changes)") : text) : err);
    });
}

void GitChangesView::updateButtons()
{
    const bool repo = !m_git->workDir().isEmpty() && !m_branchBtn->text().isEmpty();
    Group g = Unstaged;
    const auto sel = selectedFiles(&g);
    bool anyStaged = false, anyUnstaged = false;
    for (QTreeWidgetItem *it : sel) {
        const Group ig = Group(it->data(0, kGroupRole).toInt());
        anyStaged = anyStaged || ig == Staged;
        anyUnstaged = anyUnstaged || ig != Staged;
    }
    m_stageBtn->setEnabled(!m_busy && anyUnstaged);
    m_unstageBtn->setEnabled(!m_busy && anyStaged);
    m_discardBtn->setEnabled(!m_busy && anyUnstaged);
    const bool hasMessage = !m_message->toPlainText().trimmed().isEmpty();
    m_commitBtn->setEnabled(!m_busy && repo && hasMessage);
    for (QToolButton *b : {m_pullBtn, m_pushBtn, m_fetchBtn, m_branchBtn})
        b->setEnabled(!m_busy && repo);
}

void GitChangesView::afterWrite(bool ok, const QString &err, bool changesHistory, bool changesFiles)
{
    setBusy(QString());
    setStatus(ok ? QString() : err, !ok); // «Staging…» больше не нужно; итог команды допишет вызывающий
    reload();
    if (ok && changesHistory)
        emit historyChanged();
    if (changesFiles)
        emit workingTreeChanged();
}

void GitChangesView::stageSelected()
{
    QStringList paths;
    for (QTreeWidgetItem *it : selectedFiles())
        if (Group(it->data(0, kGroupRole).toInt()) != Staged)
            paths << entryOf(it).path;
    if (paths.isEmpty() || m_busy)
        return;
    setBusy(tr("Staging\u2026"));
    m_git->stage(paths, [this](bool ok, const QString &e, const QString &) { afterWrite(ok, e, false, false); });
}

void GitChangesView::unstageSelected()
{
    QStringList paths;
    for (QTreeWidgetItem *it : selectedFiles())
        if (Group(it->data(0, kGroupRole).toInt()) == Staged) {
            const GitStatusEntry e = entryOf(it);
            paths << e.path;
            if (!e.oldPath.isEmpty())
                paths << e.oldPath; // переименование — вернуть и старое имя
        }
    if (paths.isEmpty() || m_busy)
        return;
    setBusy(tr("Unstaging\u2026"));
    m_git->unstage(paths, [this](bool ok, const QString &e, const QString &) { afterWrite(ok, e, false, false); });
}

void GitChangesView::stageAll(Group g)
{
    QStringList paths;
    for (const GitStatusEntry &e : std::as_const(m_status.entries))
        if ((g == Staged) ? e.staged() : (e.unstaged() || e.conflicted()))
            paths << e.path;
    if (paths.isEmpty() || m_busy)
        return;
    if (g == Staged) {
        setBusy(tr("Unstaging\u2026"));
        m_git->unstage(paths, [this](bool ok, const QString &e, const QString &) { afterWrite(ok, e, false, false); });
    } else {
        setBusy(tr("Staging\u2026"));
        m_git->stage(paths, [this](bool ok, const QString &e, const QString &) { afterWrite(ok, e, false, false); });
    }
}

void GitChangesView::discardSelected()
{
    QStringList tracked, untracked, names;
    for (QTreeWidgetItem *it : selectedFiles()) {
        if (Group(it->data(0, kGroupRole).toInt()) == Staged)
            continue;
        const GitStatusEntry e = entryOf(it);
        (e.untracked() ? untracked : tracked) << e.path;
        names << e.path;
    }
    if (names.isEmpty() || m_busy)
        return;
    QString text = names.size() == 1
        ? tr("Discard changes in \u201c%1\u201d?").arg(names.first())
        : tr("Discard changes in %n files?", nullptr, int(names.size()));
    if (!untracked.isEmpty())
        text += QStringLiteral("\n\n") + tr("New files will be deleted: %1").arg(untracked.mid(0, 8).join(QStringLiteral(", ")));
    text += QStringLiteral("\n\n") + tr("This cannot be undone.");
    if (QMessageBox::warning(this, tr("Discard Changes"), text, QMessageBox::Discard | QMessageBox::Cancel,
                             QMessageBox::Cancel) != QMessageBox::Discard)
        return;
    setBusy(tr("Discarding\u2026"));
    m_git->discard(tracked, untracked, [this](bool ok, const QString &e, const QString &) { afterWrite(ok, e, false, true); });
}

void GitChangesView::doCommit()
{
    const QString msg = m_message->toPlainText().trimmed();
    if (msg.isEmpty() || m_busy)
        return;
    bool anyStaged = false, anyChanges = false;
    for (const GitStatusEntry &e : std::as_const(m_status.entries)) {
        anyStaged = anyStaged || e.staged();
        anyChanges = anyChanges || e.unstaged();
    }
    const bool amend = m_amend->isChecked();
    auto commitNow = [this, msg, amend] {
        setBusy(tr("Committing\u2026"));
        m_git->commit(msg, amend, [this](bool ok, const QString &e, const QString &out) {
            if (ok) {
                m_message->clear();
                m_amend->setChecked(false);
            }
            afterWrite(ok, e, true, false);
            if (ok)
                setStatus(out.section(QLatin1Char('\n'), 0, 0).trimmed()); // [main 1a2b3c4] сообщение
        });
    };
    if (!anyStaged && !amend) {
        if (!anyChanges) {
            setStatus(tr("Nothing to commit."), true);
            return;
        }
        // Как в VS Code: ничего не отмечено — предложить закоммитить всё
        if (QMessageBox::question(this, tr("Commit"),
                tr("No changes are staged. Stage all %n changed file(s) and commit them?", nullptr,
                   int(m_status.entries.size()))) != QMessageBox::Yes)
            return;
        QStringList all;
        for (const GitStatusEntry &e : std::as_const(m_status.entries))
            all << e.path;
        setBusy(tr("Staging\u2026"));
        m_git->stage(all, [this, commitNow](bool ok, const QString &e, const QString &) {
            if (!ok) {
                afterWrite(false, e, false, false);
                return;
            }
            commitNow();
        });
        return;
    }
    commitNow();
}

void GitChangesView::showBranchMenu()
{
    if (m_busy)
        return;
    const QPoint pos = m_branchBtn->mapToGlobal(QPoint(0, m_branchBtn->height()));
    m_git->refs([this, pos](bool ok, const QString &err, const QVector<GitRef> &refs) {
        if (!ok) {
            setStatus(err, true);
            return;
        }
        QMenu menu(this);
        menu.addAction(tr("New Branch\u2026"), this, &GitChangesView::newBranch);
        menu.addSeparator();
        QMenu *remote = nullptr;
        for (const GitRef &r : refs) {
            if (r.kind == GitRef::Tag)
                continue;
            if (r.kind == GitRef::Remote) {
                if (r.name.endsWith(QLatin1String("/HEAD")))
                    continue;
                if (!remote)
                    remote = new QMenu(tr("Remote Branches"), &menu);
                // origin/feature -> git checkout feature (создаст отслеживающую ветку)
                const QString local = r.name.section(QLatin1Char('/'), 1);
                remote->addAction(r.name, this, [this, local] {
                    setBusy(tr("Switching to %1\u2026").arg(local));
                    m_git->checkout(local, [this](bool ok, const QString &e, const QString &) { afterWrite(ok, e, true, true); });
                });
                continue;
            }
            QAction *a = menu.addAction(r.name);
            a->setCheckable(true);
            a->setChecked(r.current);
            if (r.current)
                continue;
            connect(a, &QAction::triggered, this, [this, name = r.name] {
                setBusy(tr("Switching to %1\u2026").arg(name));
                m_git->checkout(name, [this](bool ok, const QString &e, const QString &) { afterWrite(ok, e, true, true); });
            });
        }
        if (remote) {
            menu.addSeparator();
            menu.addMenu(remote);
        }
        menu.exec(pos);
    });
}

void GitChangesView::newBranch()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New Branch"),
                                               tr("Name of the new branch (created from the current commit):"),
                                               QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    setBusy(tr("Creating %1\u2026").arg(name));
    m_git->createBranch(name, [this](bool ok, const QString &e, const QString &) { afterWrite(ok, e, true, false); });
}

void GitChangesView::runRemote(const QString &what, std::function<void(GitClient::TextDone)> op, bool changesHistory)
{
    if (m_busy)
        return;
    setBusy(what);
    op([this, changesHistory](bool ok, const QString &e, const QString &out) {
        afterWrite(ok, e, changesHistory, changesHistory);
        if (ok) {
            // Последняя содержательная строка вывода git («Already up to date.», «main -> main»)
            const QStringList lines = summaryLines(out);
            setStatus(lines.isEmpty() ? tr("Done.") : lines.mid(qMax(0, int(lines.size()) - 2)).join(QStringLiteral("\n")));
        }
    });
}

void GitChangesView::pull(GitClient::PullMode mode)
{
    if (m_busy)
        return;
    setBusy(tr("Pulling\u2026"));
    m_git->pull(mode, [this](bool ok, const QString &e, const QString &out) {
        // Ветки разошлись, а pull.rebase не настроен — git просит выбрать способ
        if (!ok && (e.contains(QLatin1String("divergent branches")) || e.contains(QLatin1String("how to reconcile")))) {
            setBusy(QString());
            QMessageBox box(QMessageBox::Question, tr("Pull"),
                            tr("Your branch and the remote both have new commits.\n\n"
                               "Merge creates a merge commit; Rebase puts your commits on top of the remote ones."),
                            QMessageBox::NoButton, this);
            QPushButton *merge = box.addButton(tr("Merge"), QMessageBox::AcceptRole);
            QPushButton *rebase = box.addButton(tr("Rebase"), QMessageBox::AcceptRole);
            box.addButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() == static_cast<QAbstractButton *>(merge))
                pull(GitClient::PullMode::Merge);
            else if (box.clickedButton() == static_cast<QAbstractButton *>(rebase))
                pull(GitClient::PullMode::Rebase);
            else
                setStatus(tr("Pull cancelled: the branches have diverged."), true);
            return;
        }
        afterWrite(ok, e, true, true);
        if (ok) {
            const QStringList lines = summaryLines(out);
            setStatus(lines.isEmpty() ? tr("Pulled.") : lines.mid(qMax(0, int(lines.size()) - 2)).join(QStringLiteral("\n")));
        }
    });
}

void GitChangesView::push()
{
    if (m_busy)
        return;
    setBusy(tr("Pushing\u2026"));
    m_git->push(false, QString(), [this](bool ok, const QString &e, const QString &out) {
        if (!ok && (e.contains(QLatin1String("has no upstream branch")) || e.contains(QLatin1String("no upstream")))) {
            setBusy(QString());
            const QString branch = m_status.branch;
            if (QMessageBox::question(this, tr("Push"),
                    tr("Branch \u201c%1\u201d is not on the remote yet. Push it to origin and track it?").arg(branch))
                != QMessageBox::Yes) {
                setStatus(e, true);
                return;
            }
            runRemote(tr("Pushing\u2026"), [this, branch](GitClient::TextDone d) { m_git->push(true, branch, std::move(d)); }, true);
            return;
        }
        afterWrite(ok, e, true, false);
        if (ok) {
            const QStringList lines = summaryLines(out);
            setStatus(lines.isEmpty() ? tr("Pushed.") : lines.mid(qMax(0, int(lines.size()) - 2)).join(QStringLiteral("\n")));
        }
    });
}

void GitChangesView::showContextMenu(const QPoint &pos)
{
    QTreeWidgetItem *at = m_files->itemAt(pos);
    if (!at)
        return;
    if (!at->isSelected()) {
        m_files->clearSelection();
        at->setSelected(true);
    }
    QMenu menu(this);
    if (at->data(0, kIsGroupRole).toBool()) {
        const Group g = Group(at->data(0, kGroupRole).toInt());
        if (g == Staged)
            menu.addAction(tr("Unstage All"), this, [this] { stageAll(Staged); });
        else
            menu.addAction(tr("Stage All"), this, [this, g] { stageAll(g); });
        if (g == Unstaged)
            menu.addAction(tr("Discard All\u2026"), this, &GitChangesView::discardSelected);
    } else {
        const Group g = Group(at->data(0, kGroupRole).toInt());
        const GitStatusEntry e = entryOf(at);
        menu.addAction(tr("Open File"), this, [this, e] {
            m_host->openFileAt(m_git->workDir() + QLatin1Char('/') + e.path, 0);
        });
        menu.addSeparator();
        if (g == Staged)
            menu.addAction(tr("Unstage"), this, &GitChangesView::unstageSelected);
        else
            menu.addAction(g == Conflicts ? tr("Mark Resolved (Stage)") : tr("Stage"), this, &GitChangesView::stageSelected);
        if (g == Unstaged)
            menu.addAction(tr("Discard Changes\u2026"), this, &GitChangesView::discardSelected);
    }
    menu.exec(m_files->viewport()->mapToGlobal(pos));
}
