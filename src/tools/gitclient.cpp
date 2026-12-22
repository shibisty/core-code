#include "gitclient.h"
#include "backendworker.h"
#include "toolview.h"

GitClient::GitClient(ToolHost *host, QObject *parent) : QObject(parent), m_host(host) {}

void GitClient::run(const QStringList &args, TextDone done, qint64 maxBytes, QList<int> okExitCodes, bool stderrAsText)
{
    BackendWorker *w = m_host->toolConnection();
    if (!w) {
        done(false, tr("Not connected."), QString());
        return;
    }
    QStringList full{QStringLiteral("--no-pager"), QStringLiteral("-c"), QStringLiteral("core.quotepath=false")};
    full += args;
    Q_UNUSED(maxBytes) // лимит по умолчанию (8 МБ) задаётся в CommandExecutor::exec
    w->runCommand(m_workDir, QStringLiteral("git"), full, this,
                  [done = std::move(done), okExitCodes, stderrAsText](const BackendWorker::CommandOutcome &o) {
        if (!o.started) {
            done(false, o.error, QString());
            return;
        }
        if (!okExitCodes.contains(o.result.exitCode)) {
            QString e = QString::fromUtf8(o.result.err).trimmed();
            const QString out = QString::fromUtf8(o.result.out).trimmed();
            if (e.isEmpty())
                e = out; // git commit пишет «nothing to commit» в stdout
            else if (!out.isEmpty() && stderrAsText)
                e = out + QLatin1Char('\n') + e;
            if (e.isEmpty())
                e = QStringLiteral("git exited with code %1").arg(o.result.exitCode);
            done(false, e, QString());
            return;
        }
        QString text = QString::fromUtf8(o.result.out);
        if (stderrAsText) { // pull/push/fetch рассказывают о результате в stderr
            const QString err = QString::fromUtf8(o.result.err).trimmed();
            if (!err.isEmpty())
                text += (text.isEmpty() ? QString() : QStringLiteral("\n")) + err;
        }
        done(true, QString(), text);
    });
}

void GitClient::topLevel(TextDone done)
{
    run({QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel")},
        [done = std::move(done)](bool ok, const QString &e, const QString &t) { done(ok, e, t.trimmed()); });
}

void GitClient::log(const LogQuery &q, std::function<void(bool, const QString &, const QVector<GitCommit> &)> done)
{
    QStringList a{QStringLiteral("log"),
                  QStringLiteral("--format=%H%x1f%P%x1f%an%x1f%ae%x1f%at%x1f%D%x1f%s%x1e"),
                  QStringLiteral("--skip=%1").arg(q.skip),
                  QStringLiteral("-n"), QString::number(q.count)};
    if (!q.grep.isEmpty())
        a << QStringLiteral("--grep=") + q.grep << QStringLiteral("-i");
    if (!q.author.isEmpty())
        a << QStringLiteral("--author=") + q.author << QStringLiteral("-i");
    a << (q.rev.isEmpty() ? QStringLiteral("HEAD") : q.rev) << QStringLiteral("--");
    run(a, [done = std::move(done)](bool ok, const QString &e, const QString &t) {
        done(ok, e, ok ? parseLog(t) : QVector<GitCommit>());
    });
}

QVector<GitCommit> GitClient::parseLog(const QString &text)
{
    QVector<GitCommit> out;
    const QStringList records = text.split(QChar(0x1e), Qt::SkipEmptyParts);
    for (const QString &rec : records) {
        QString r = rec;
        while (r.startsWith(QLatin1Char('\n')) || r.startsWith(QLatin1Char('\r')))
            r.remove(0, 1);
        const QStringList f = r.split(QChar(0x1f));
        if (f.size() < 7)
            continue;
        GitCommit c;
        c.hash = f[0].trimmed();
        c.parents = f[1].split(QLatin1Char(' '), Qt::SkipEmptyParts);
        c.author = f[2];
        c.email = f[3];
        c.date = QDateTime::fromSecsSinceEpoch(f[4].toLongLong());
        c.refs = f[5];
        c.subject = f.mid(6).join(QChar(0x1f)); // тема не содержит 0x1f, но на всякий случай
        out.push_back(c);
    }
    return out;
}

void GitClient::refs(std::function<void(bool, const QString &, const QVector<GitRef> &)> done)
{
    run({QStringLiteral("for-each-ref"),
         QStringLiteral("--format=%(refname)%1f%(HEAD)"),
         QStringLiteral("refs/heads"), QStringLiteral("refs/remotes"), QStringLiteral("refs/tags")},
        [done = std::move(done)](bool ok, const QString &e, const QString &t) {
        QVector<GitRef> out;
        if (ok) {
            for (const QString &line : t.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                // %1f в формате for-each-ref git превращает в байт 0x1f
                const QStringList parts = line.split(QChar(0x1f));
                const QString full = parts.value(0).trimmed();
                const bool cur = parts.value(1).trimmed() == QLatin1String("*");
                GitRef r;
                r.current = cur;
                if (full.startsWith(QStringLiteral("refs/heads/"))) {
                    r.kind = GitRef::Local;
                    r.name = full.mid(11);
                } else if (full.startsWith(QStringLiteral("refs/remotes/"))) {
                    r.kind = GitRef::Remote;
                    r.name = full.mid(13);
                    if (r.name.endsWith(QStringLiteral("/HEAD")))
                        continue;
                } else if (full.startsWith(QStringLiteral("refs/tags/"))) {
                    r.kind = GitRef::Tag;
                    r.name = full.mid(10);
                } else {
                    continue;
                }
                out.push_back(r);
            }
        }
        done(ok, e, out);
    });
}

void GitClient::commitInfo(const QString &hash, TextDone done)
{
    run({QStringLiteral("show"), QStringLiteral("-s"), QStringLiteral("--date=iso"),
         QStringLiteral("--format=%an <%ae>%n%ad%n%n%B"), hash}, std::move(done));
}

void GitClient::changedFiles(const QString &hash,
                             std::function<void(bool, const QString &, const QVector<GitFileChange> &)> done)
{
    run({QStringLiteral("show"), QStringLiteral("--format="), QStringLiteral("--name-status"),
         QStringLiteral("-M"), QStringLiteral("-m"), QStringLiteral("--first-parent"), hash},
        [done = std::move(done)](bool ok, const QString &e, const QString &t) {
        done(ok, e, ok ? parseNameStatus(t) : QVector<GitFileChange>());
    });
}

QVector<GitFileChange> GitClient::parseNameStatus(const QString &text)
{
    QVector<GitFileChange> out;
    for (const QString &line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.size() < 2)
            continue;
        GitFileChange c;
        c.status = f[0].left(1);
        if ((c.status == QLatin1String("R") || c.status == QLatin1String("C")) && f.size() >= 3) {
            c.oldPath = f[1];
            c.path = f[2];
        } else {
            c.path = f[1];
        }
        out.push_back(c);
    }
    return out;
}

void GitClient::diff(const QString &hash, const QString &path, const QString &oldPath, TextDone done)
{
    QStringList a{QStringLiteral("show"), QStringLiteral("--format="), QStringLiteral("-M"),
                  QStringLiteral("-m"), QStringLiteral("--first-parent"), hash};
    if (!path.isEmpty()) {
        a << QStringLiteral("--");
        if (!oldPath.isEmpty())
            a << oldPath;
        a << path;
    }
    run(a, std::move(done));
}

// ---------------------------------------------------------------------
// Рабочая копия
// ---------------------------------------------------------------------

GitStatus GitClient::parseStatus(const QString &text)
{
    GitStatus st;
    const QStringList parts = text.split(QChar(0), Qt::SkipEmptyParts);
    for (int i = 0; i < parts.size(); ++i) {
        const QString &p = parts[i];
        if (p.startsWith(QLatin1String("## "))) {
            // ## main...origin/main [ahead 1, behind 2] | ## HEAD (no branch) | ## No commits yet on main
            QString h = p.mid(3);
            if (h.startsWith(QLatin1String("No commits yet on "))) {
                st.initial = true;
                st.branch = h.mid(18).trimmed();
                continue;
            }
            if (h.startsWith(QLatin1String("HEAD (no branch)"))) {
                st.detached = true;
                continue;
            }
            const int br = h.indexOf(QLatin1String(" ["));
            QString track;
            if (br >= 0) {
                track = h.mid(br + 2, h.size() - br - 3);
                h = h.left(br);
            }
            const int dots = h.indexOf(QLatin1String("..."));
            st.branch = dots >= 0 ? h.left(dots) : h;
            st.upstream = dots >= 0 ? h.mid(dots + 3) : QString();
            for (const QString &t : track.split(QLatin1String(", "), Qt::SkipEmptyParts)) {
                if (t.startsWith(QLatin1String("ahead ")))
                    st.ahead = t.mid(6).toInt();
                else if (t.startsWith(QLatin1String("behind ")))
                    st.behind = t.mid(7).toInt();
            }
            continue;
        }
        if (p.size() < 4)
            continue;
        GitStatusEntry e;
        e.index = p.at(0);
        e.work = p.at(1);
        e.path = p.mid(3);
        if ((e.index == QLatin1Char('R') || e.index == QLatin1Char('C')) && i + 1 < parts.size())
            e.oldPath = parts[++i]; // при -z старое имя — следующим элементом
        st.entries.push_back(e);
    }
    return st;
}

void GitClient::status(std::function<void(bool, const QString &, const GitStatus &)> done)
{
    run({QStringLiteral("status"), QStringLiteral("--porcelain=v1"), QStringLiteral("-z"), QStringLiteral("-b"),
         QStringLiteral("--untracked-files=all")},
        [done = std::move(done)](bool ok, const QString &e, const QString &t) {
            done(ok, e, ok ? parseStatus(t) : GitStatus());
        });
}

void GitClient::workingDiff(const GitStatusEntry &e, bool staged, TextDone done)
{
    if (e.untracked()) {
        // Новый файл целиком: diff с пустым (код выхода 1 — «есть различия», не ошибка)
        run({QStringLiteral("diff"), QStringLiteral("--no-index"), QStringLiteral("--"),
             QStringLiteral("/dev/null"), e.path}, std::move(done), 8 * 1024 * 1024, {0, 1});
        return;
    }
    QStringList a{QStringLiteral("diff"), QStringLiteral("-M")};
    if (staged)
        a << QStringLiteral("--cached");
    a << QStringLiteral("--");
    if (!e.oldPath.isEmpty() && staged)
        a << e.oldPath;
    a << e.path;
    run(a, std::move(done));
}

void GitClient::stage(const QStringList &paths, TextDone done)
{
    // -A: удалённые файлы тоже попадают в индекс как удаление
    run(QStringList{QStringLiteral("add"), QStringLiteral("-A"), QStringLiteral("--")} + paths, std::move(done));
}

void GitClient::unstage(const QStringList &paths, TextDone done)
{
    run(QStringList{QStringLiteral("reset"), QStringLiteral("-q"), QStringLiteral("--")} + paths, std::move(done));
}

void GitClient::discard(const QStringList &tracked, const QStringList &untracked, TextDone done)
{
    // Сначала отслеживаемые (checkout из индекса), потом удаляем новые файлы
    auto cleanUntracked = [this, untracked](TextDone d) {
        if (untracked.isEmpty()) {
            d(true, QString(), QString());
            return;
        }
        run(QStringList{QStringLiteral("clean"), QStringLiteral("-f"), QStringLiteral("--")} + untracked, std::move(d));
    };
    if (tracked.isEmpty()) {
        cleanUntracked(std::move(done));
        return;
    }
    run(QStringList{QStringLiteral("checkout"), QStringLiteral("--")} + tracked,
        [cleanUntracked, done = std::move(done)](bool ok, const QString &e, const QString &) mutable {
            if (!ok) {
                done(false, e, QString());
                return;
            }
            cleanUntracked(std::move(done));
        });
}

void GitClient::commit(const QString &message, bool amend, TextDone done)
{
    QStringList a{QStringLiteral("commit"), QStringLiteral("-m"), message};
    if (amend)
        a << QStringLiteral("--amend");
    run(a, std::move(done));
}

void GitClient::lastCommitMessage(TextDone done)
{
    run({QStringLiteral("log"), QStringLiteral("-1"), QStringLiteral("--format=%B")}, std::move(done));
}

void GitClient::checkout(const QString &ref, TextDone done)
{
    run({QStringLiteral("checkout"), ref}, std::move(done), 8 * 1024 * 1024, {0}, true);
}

void GitClient::createBranch(const QString &name, TextDone done)
{
    run({QStringLiteral("checkout"), QStringLiteral("-b"), name}, std::move(done), 8 * 1024 * 1024, {0}, true);
}

void GitClient::pull(PullMode mode, TextDone done)
{
    QStringList a{QStringLiteral("pull"), QStringLiteral("--progress")};
    if (mode == PullMode::Merge)
        a << QStringLiteral("--no-rebase");
    else if (mode == PullMode::Rebase)
        a << QStringLiteral("--rebase");
    run(a, std::move(done), 8 * 1024 * 1024, {0}, true);
}

void GitClient::push(bool setUpstream, const QString &branch, TextDone done)
{
    QStringList a{QStringLiteral("push"), QStringLiteral("--progress")};
    if (setUpstream)
        a << QStringLiteral("-u") << QStringLiteral("origin") << branch;
    run(a, std::move(done), 8 * 1024 * 1024, {0}, true);
}

void GitClient::fetch(TextDone done)
{
    run({QStringLiteral("fetch"), QStringLiteral("--all"), QStringLiteral("--prune"), QStringLiteral("--progress")},
        std::move(done), 8 * 1024 * 1024, {0}, true);
}
