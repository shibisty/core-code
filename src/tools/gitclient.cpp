#include "gitclient.h"
#include "backendworker.h"
#include "toolview.h"

GitClient::GitClient(ToolHost *host, QObject *parent) : QObject(parent), m_host(host) {}

void GitClient::run(const QStringList &args, TextDone done, qint64 maxBytes)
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
                  [done = std::move(done)](const BackendWorker::CommandOutcome &o) {
        if (!o.started) {
            done(false, o.error, QString());
            return;
        }
        if (o.result.exitCode != 0) {
            QString e = QString::fromUtf8(o.result.err).trimmed();
            if (e.isEmpty())
                e = QStringLiteral("git exited with code %1").arg(o.result.exitCode);
            done(false, e, QString());
            return;
        }
        done(true, QString(), QString::fromUtf8(o.result.out));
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
