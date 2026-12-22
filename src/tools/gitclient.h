#pragma once

#include <QDateTime>
#include <QObject>
#include <QStringList>
#include <QVector>
#include <functional>

class ToolHost;

struct GitCommit {
    QString hash;
    QStringList parents;
    QString author;
    QString email;
    QDateTime date;
    QString refs;     // "HEAD -> main, origin/main, tag: v1"
    QString subject;
};

struct GitRef {
    enum Kind { Local, Remote, Tag };
    QString name;     // для отображения: main, origin/main, v1
    Kind kind = Local;
    bool current = false;
};

struct GitFileChange {
    QString status;   // M A D R C T ...
    QString path;
    QString oldPath;  // для переименований
};

// Состояние рабочей копии (git status)
struct GitStatusEntry {
    QChar index;      // X: состояние в индексе (staged)
    QChar work;       // Y: в рабочей папке
    QString path;
    QString oldPath;  // для переименований
    bool untracked() const { return index == QLatin1Char('?'); }
    bool conflicted() const
    {
        return index == QLatin1Char('U') || work == QLatin1Char('U')
            || (index == QLatin1Char('A') && work == QLatin1Char('A'))
            || (index == QLatin1Char('D') && work == QLatin1Char('D'));
    }
    bool staged() const { return !untracked() && !conflicted() && index != QLatin1Char(' '); }
    bool unstaged() const { return untracked() || (!conflicted() && work != QLatin1Char(' ')); }
};

struct GitStatus {
    QString branch;       // пусто — detached HEAD
    QString upstream;     // origin/main
    int ahead = 0;
    int behind = 0;
    bool detached = false;
    bool initial = false; // ещё нет коммитов
    QVector<GitStatusEntry> entries;
};

// Git через CommandExecutor: те же команды работают и локально, и по SSH.
// Все вызовы асинхронные (BackendWorker), колбэки приходят в поток UI.
class GitClient : public QObject
{
    Q_OBJECT
public:
    explicit GitClient(ToolHost *host, QObject *parent = nullptr);

    void setWorkDir(const QString &dir) { m_workDir = dir; }
    QString workDir() const { return m_workDir; }

    using TextDone = std::function<void(bool ok, const QString &error, const QString &text)>;

    // Корень репозитория; ошибка — если папка не под git.
    void topLevel(TextDone done);

    struct LogQuery {
        QString rev;        // "" = HEAD; "--all" = все ветки; иначе имя/хеш
        QString grep;       // по сообщению
        QString author;     // по автору
        int skip = 0;
        int count = 300;
    };
    void log(const LogQuery &q, std::function<void(bool ok, const QString &error,
                                                   const QVector<GitCommit> &commits)> done);
    void refs(std::function<void(bool ok, const QString &error, const QVector<GitRef> &refs)> done);
    void commitInfo(const QString &hash, TextDone done);   // полный заголовок и сообщение
    void changedFiles(const QString &hash, std::function<void(bool ok, const QString &error,
                                                              const QVector<GitFileChange> &files)> done);
    // path пустой — diff всего коммита
    void diff(const QString &hash, const QString &path, const QString &oldPath, TextDone done);

    // --- рабочая копия и изменения ---
    void status(std::function<void(bool ok, const QString &error, const GitStatus &st)> done);
    // diff файла рабочей копии: staged — из индекса (--cached), untracked — весь файл как добавленный
    void workingDiff(const GitStatusEntry &e, bool staged, TextDone done);
    void stage(const QStringList &paths, TextDone done);
    void unstage(const QStringList &paths, TextDone done);
    void discard(const QStringList &tracked, const QStringList &untracked, TextDone done);
    void commit(const QString &message, bool amend, TextDone done);
    void lastCommitMessage(TextDone done);
    void checkout(const QString &ref, TextDone done);
    void createBranch(const QString &name, TextDone done); // и переключиться на неё
    enum class PullMode { Default, Merge, Rebase };
    void pull(PullMode mode, TextDone done);
    void push(bool setUpstream, const QString &branch, TextDone done);
    void fetch(TextDone done);

    static QVector<GitCommit> parseLog(const QString &text);
    static GitStatus parseStatus(const QString &text); // porcelain v1 -z -b
    static QVector<GitFileChange> parseNameStatus(const QString &text);

private:
    // okExitCodes — коды выхода, которые не ошибка (diff --no-index возвращает 1)
    void run(const QStringList &args, TextDone done, qint64 maxBytes = 8 * 1024 * 1024,
             QList<int> okExitCodes = {0}, bool stderrAsText = false);

    ToolHost *m_host;
    QString m_workDir;
};
