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

// Git через CommandExecutor: те же команды работают и локально, и по SSH.
// Все вызовы асинхронные (BackendWorker), колбэки приходят в поток UI.
// Только чтение: коммитов/ветки не меняет.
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

    static QVector<GitCommit> parseLog(const QString &text);
    static QVector<GitFileChange> parseNameStatus(const QString &text);

private:
    void run(const QStringList &args, TextDone done, qint64 maxBytes = 8 * 1024 * 1024);

    ToolHost *m_host;
    QString m_workDir;
};
