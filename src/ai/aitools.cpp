#include "aitools.h"

#include "backendworker.h"
#include "commandexecutor.h"
#include "filebackend.h"
#include "toolview.h"
#include "mcpclient.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>
#include <algorithm>

namespace AiTools {

namespace {

AiHost *g_host = nullptr;

constexpr qint64 kMaxReadBytes = 4 * 1024 * 1024;
constexpr int kMaxOutput = 60000;

QJsonObject json(const char *text)
{
    return QJsonDocument::fromJson(QByteArray(text)).object();
}

Result ok(const QString &text) { return Result{text, false}; }
Result fail(const QString &text) { return Result{text, true}; }

ToolHost *host() { return g_host ? g_host->aiToolHost() : nullptr; }

bool isLocalProfile()
{
    ToolHost *h = host();
    return h && h->currentProfile().type == QLatin1String("local");
}

// Путь от модели -> путь на подключении. Относительный — от корня дерева.
QString resolve(const QString &path)
{
    ToolHost *h = host();
    const QString root = h ? h->currentRoot() : QString();
    QString p = path.trimmed();
    if (p.isEmpty() || p == QLatin1String("."))
        return root;
    if (isLocalProfile()) {
        p = QDir::fromNativeSeparators(p);
        return QDir::cleanPath(QFileInfo(p).isAbsolute() ? p : QDir(root).filePath(p));
    }
    if (p.startsWith(QLatin1Char('/')))
        return QDir::cleanPath(p);
    return QDir::cleanPath(root + QLatin1Char('/') + p);
}

QString truncated(QString s, int max = kMaxOutput)
{
    if (s.size() > max)
        s = s.left(max) + QStringLiteral("\n[... output truncated]");
    return s;
}

// Работа с подключением — в потоке инструментов; done приходит в поток UI.
void runJob(std::function<Result(FileBackend *)> job, const Done &done)
{
    ToolHost *h = host();
    BackendWorker *w = h ? h->toolConnection() : nullptr;
    if (!w) {
        done(fail(QStringLiteral("No connection is open in Core Code. Ask the user to connect to a folder or server first.")));
        return;
    }
    w->run([job](FileBackend *b) -> Result {
        if (!b)
            return fail(QStringLiteral("Could not connect to the server."));
        return job(b);
    }, qApp, [done](const Result &r) { done(r); });
}

// ---- файлы (в потоке инструментов)

bool readText(FileBackend *b, const QString &path, QString *text, QString *err)
{
    QByteArray data;
    if (b->isDirectAccess()) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            *err = QStringLiteral("Cannot open %1: %2").arg(path, f.errorString());
            return false;
        }
        if (f.size() > kMaxReadBytes) {
            *err = QStringLiteral("%1 is too large (%2 bytes)").arg(path).arg(f.size());
            return false;
        }
        data = f.readAll();
    } else {
        QTemporaryDir tmp;
        const QString local = tmp.filePath(QStringLiteral("file"));
        if (!b->downloadFile(path, local)) {
            *err = QStringLiteral("Cannot read %1: %2").arg(path, b->lastError());
            return false;
        }
        QFile f(local);
        if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxReadBytes) {
            *err = QStringLiteral("%1 is too large or unreadable").arg(path);
            return false;
        }
        data = f.readAll();
    }
    if (data.left(8192).contains('\0')) {
        *err = QStringLiteral("%1 looks like a binary file").arg(path);
        return false;
    }
    *text = QString::fromUtf8(data);
    return true;
}

bool writeText(FileBackend *b, const QString &path, const QString &text, QString *err)
{
    const QByteArray data = text.toUtf8();
    if (b->isDirectAccess()) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
            *err = QStringLiteral("Cannot write %1: %2").arg(path, f.errorString());
            return false;
        }
        return true;
    }
    QTemporaryDir tmp;
    const QString local = tmp.filePath(QStringLiteral("file"));
    QFile f(local);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) {
        *err = QStringLiteral("Cannot create a temporary file");
        return false;
    }
    f.close();
    if (!b->uploadFile(local, path)) {
        *err = QStringLiteral("Cannot write %1: %2").arg(path, b->lastError());
        return false;
    }
    return true;
}

// Программа "на месте" подключения: локально — процесс, по SSH — exec-канал
Result exec(FileBackend *b, const QString &workDir, const QString &program, const QStringList &args,
            bool reportExitCode)
{
    CommandExecutor *ex = executorOf(b);
    if (!ex)
        return fail(QStringLiteral("This connection type (FTP) cannot run commands."));
    ExecResult r;
    if (!ex->exec(workDir, program, args, r, 2 * 1024 * 1024))
        return fail(ex->execError());
    QString out = QString::fromUtf8(r.out);
    const QString err = QString::fromUtf8(r.err).trimmed();
    if (!err.isEmpty())
        out += (out.isEmpty() ? QString() : QStringLiteral("\n")) + QStringLiteral("[stderr]\n") + err;
    if (reportExitCode)
        out = QStringLiteral("[exit code %1]\n").arg(r.exitCode) + out;
    if (r.truncated)
        out += QStringLiteral("\n[... output truncated]");
    return Result{truncated(out), !reportExitCode && r.exitCode != 0};
}

QStringList shellCommand(const QString &command, QString *program)
{
#ifdef Q_OS_WIN
    if (isLocalProfile()) {
        *program = QStringLiteral("cmd");
        return {QStringLiteral("/c"), command};
    }
#endif
    *program = QStringLiteral("sh");
    return {QStringLiteral("-c"), command};
}

// ---- поиск по локальной папке (без grep — Windows)
Result searchLocal(const QString &root, const QString &query, bool regex, bool ignoreCase, int maxResults)
{
    QRegularExpression re;
    if (regex) {
        re.setPattern(query);
        if (ignoreCase)
            re.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
        if (!re.isValid())
            return fail(QStringLiteral("Invalid regular expression: %1").arg(re.errorString()));
    }
    static const QStringList skip = {QStringLiteral(".git"), QStringLiteral("node_modules"), QStringLiteral(".svn"),
                                     QStringLiteral(".qtcreator"), QStringLiteral("__pycache__")};
    QStringList hits;
    int files = 0;
    QDirIterator it(root, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext() && hits.size() < maxResults && files < 30000) {
        const QString path = it.next();
        const QString rel = QDir(root).relativeFilePath(path);
        bool skipped = false;
        for (const QString &part : rel.split(QLatin1Char('/')))
            skipped = skipped || skip.contains(part) || part.startsWith(QLatin1String("build"));
        if (skipped || it.fileInfo().size() > 2 * 1024 * 1024)
            continue;
        ++files;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray data = f.readAll();
        if (data.left(8192).contains('\0'))
            continue;
        const QStringList lines = QString::fromUtf8(data).split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size() && hits.size() < maxResults; ++i) {
            const QString &l = lines.at(i);
            const bool match = regex ? re.match(l).hasMatch()
                                     : l.contains(query, ignoreCase ? Qt::CaseInsensitive : Qt::CaseSensitive);
            if (match)
                hits << QStringLiteral("%1:%2: %3").arg(rel).arg(i + 1).arg(l.trimmed().left(300));
        }
    }
    if (hits.isEmpty())
        return ok(QStringLiteral("No matches."));
    QString out = hits.join(QLatin1Char('\n'));
    if (hits.size() >= maxResults)
        out += QStringLiteral("\n[... more matches not shown; narrow the search]");
    return ok(out);
}

bool gitArgsAllowed(const QStringList &args, QString *why)
{
    static const QStringList readOnly = {
        QStringLiteral("status"), QStringLiteral("log"), QStringLiteral("show"), QStringLiteral("diff"),
        QStringLiteral("blame"), QStringLiteral("ls-files"), QStringLiteral("rev-parse"), QStringLiteral("grep"),
        QStringLiteral("shortlog"), QStringLiteral("describe"), QStringLiteral("rev-list"), QStringLiteral("cat-file"),
        QStringLiteral("ls-tree"), QStringLiteral("reflog")};
    static const QStringList listing = {QStringLiteral("branch"), QStringLiteral("tag"), QStringLiteral("remote"),
                                        QStringLiteral("stash")};
    static const QStringList listingFlags = {
        QStringLiteral("-a"), QStringLiteral("-r"), QStringLiteral("-v"), QStringLiteral("-vv"), QStringLiteral("--all"),
        QStringLiteral("--list"), QStringLiteral("-l"), QStringLiteral("--show-current"), QStringLiteral("list")};
    if (args.isEmpty()) {
        *why = QStringLiteral("No git command given.");
        return false;
    }
    const QString cmd = args.first();
    if (readOnly.contains(cmd)) {
        if (cmd == QLatin1String("reflog") && args.size() > 1 && !args.at(1).startsWith(QLatin1Char('-'))
            && args.at(1) != QLatin1String("show")) {
            *why = QStringLiteral("Only reading the reflog is allowed.");
            return false;
        }
        for (const QString &a : args)
            if (a.startsWith(QLatin1String("--output")) || a == QLatin1String("--ext-diff")) {
                *why = QStringLiteral("Option %1 is not allowed.").arg(a);
                return false;
            }
        return true;
    }
    if (listing.contains(cmd)) {
        for (int i = 1; i < args.size(); ++i)
            if (!listingFlags.contains(args.at(i))) {
                *why = QStringLiteral("git %1 is only allowed for listing (e.g. git %1 -a). "
                                      "Use run_command for changes.").arg(cmd);
                return false;
            }
        return true;
    }
    *why = QStringLiteral("git %1 changes the repository; use run_command (it asks the user).").arg(cmd);
    return false;
}

QString argPath(const QJsonObject &a) { return resolve(a.value(QStringLiteral("path")).toString()); }

// ---- выполнение инструмента (права уже проверены)
Tool fromMcp(const McpTool &m)
{
    Tool t;
    t.name = m.fullName;
    t.description = QStringLiteral("[MCP server \"%1\"] %2").arg(m.server, m.description);
    t.schema = m.schema;
    t.kind = m.readOnly ? Kind::Read : Kind::Modify;
    return t;
}

bool isMcp(const QString &name) { return name.startsWith(QLatin1String("mcp__")); }

void execute(const QString &name, const QJsonObject &a, const Done &done)
{
    if (isMcp(name)) {
        McpManager::instance()->callTool(name, a, [done](bool isError, const QString &text) {
            done(Result{truncated(text.isEmpty() ? QStringLiteral("(no output)") : text), isError});
        });
        return;
    }
    if (name == QLatin1String("get_state")) {
        done(ok(contextSummary()));

    } else if (name == QLatin1String("list_directory")) {
        const QString path = argPath(a);
        runJob([path](FileBackend *b) -> Result {
            QVector<FileEntry> entries;
            if (!b->listDir(path, entries))
                return fail(QStringLiteral("Cannot list %1: %2").arg(path, b->lastError()));
            std::sort(entries.begin(), entries.end(), [](const FileEntry &x, const FileEntry &y) {
                if (x.isDir != y.isDir)
                    return x.isDir;
                return x.name.compare(y.name, Qt::CaseInsensitive) < 0;
            });
            QStringList lines{QStringLiteral("%1 (%2 entries)").arg(path).arg(entries.size())};
            for (int i = 0; i < entries.size() && i < 1000; ++i) {
                const FileEntry &e = entries.at(i);
                lines << (e.isDir ? e.name + QLatin1Char('/') : QStringLiteral("%1  (%2 bytes)").arg(e.name).arg(e.size));
            }
            if (entries.size() > 1000)
                lines << QStringLiteral("[... %1 more]").arg(entries.size() - 1000);
            return ok(lines.join(QLatin1Char('\n')));
        }, done);

    } else if (name == QLatin1String("read_text_file")) {
        const QString path = argPath(a);
        const int start = qMax(1, a.value(QStringLiteral("start_line")).toInt(1));
        const int maxLines = qBound(1, a.value(QStringLiteral("max_lines")).toInt(1500), 4000);
        runJob([path, start, maxLines](FileBackend *b) -> Result {
            QString text, err;
            if (!readText(b, path, &text, &err))
                return fail(err);
            const QStringList lines = text.split(QLatin1Char('\n'));
            const int end = qMin(int(lines.size()), start - 1 + maxLines);
            QString out = QStringLiteral("%1 (%2 lines)\n").arg(path).arg(lines.size());
            for (int i = start - 1; i < end; ++i) {
                QString l = lines.at(i);
                if (l.endsWith(QLatin1Char('\r')))
                    l.chop(1);
                out += QStringLiteral("%1| %2\n").arg(i + 1, 5).arg(l);
            }
            if (end < lines.size())
                out += QStringLiteral("[... lines %1-%2 not shown; use start_line]").arg(end + 1).arg(lines.size());
            return ok(truncated(out, 200000));
        }, done);

    } else if (name == QLatin1String("search_text")) {
        const QString query = a.value(QStringLiteral("query")).toString();
        if (query.isEmpty()) {
            done(fail(QStringLiteral("query is empty")));
            return;
        }
        const QString path = argPath(a);
        const bool regex = a.value(QStringLiteral("regex")).toBool(false);
        const bool ignoreCase = a.value(QStringLiteral("ignore_case")).toBool(true);
        const int maxResults = qBound(1, a.value(QStringLiteral("max_results")).toInt(200), 1000);
        runJob([=](FileBackend *b) -> Result {
            if (b->isDirectAccess())
                return searchLocal(path, query, regex, ignoreCase, maxResults);
            QStringList args{QStringLiteral("-rnI"), QStringLiteral("--exclude-dir=.git"),
                             QStringLiteral("--exclude-dir=node_modules"), regex ? QStringLiteral("-E") : QStringLiteral("-F")};
            if (ignoreCase)
                args << QStringLiteral("-i");
            args << QStringLiteral("-e") << query << QStringLiteral(".");
            Result r = exec(b, path, QStringLiteral("grep"), args, false);
            if (r.error && r.text.trimmed().isEmpty())
                return ok(QStringLiteral("No matches."));
            QStringList lines = r.text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            if (lines.size() > maxResults) {
                lines = lines.mid(0, maxResults);
                lines << QStringLiteral("[... more matches not shown; narrow the search]");
            }
            return ok(lines.join(QLatin1Char('\n')));
        }, done);

    } else if (name == QLatin1String("git")) {
        QStringList args;
        for (const QJsonValue &v : a.value(QStringLiteral("args")).toArray())
            args << v.toString();
        QString why;
        if (!gitArgsAllowed(args, &why)) {
            done(fail(why));
            return;
        }
        const QString dir = a.contains(QStringLiteral("path")) ? argPath(a) : host()->currentDirectory();
        QStringList full{QStringLiteral("--no-pager"), QStringLiteral("-c"), QStringLiteral("core.quotepath=false")};
        full += args;
        runJob([dir, full](FileBackend *b) { return exec(b, dir, QStringLiteral("git"), full, false); }, done);

    } else if (name == QLatin1String("open_in_editor")) {
        const QString path = argPath(a);
        g_host->aiOpenFile(path, a.value(QStringLiteral("line")).toInt(0));
        done(ok(QStringLiteral("Opened %1 in the editor.").arg(path)));

    } else if (name == QLatin1String("write_text_file")) {
        const QString path = argPath(a);
        const QString content = a.value(QStringLiteral("content")).toString();
        runJob([path, content](FileBackend *b) -> Result {
            QString err;
            if (!writeText(b, path, content, &err))
                return fail(err);
            return ok(QStringLiteral("Wrote %1 (%2 bytes).").arg(path).arg(content.toUtf8().size()));
        }, [path, done](const Result &r) {
            if (!r.error && g_host)
                g_host->aiFileChanged(path);
            done(r);
        });

    } else if (name == QLatin1String("replace_in_file")) {
        const QString path = argPath(a);
        const QString oldText = a.value(QStringLiteral("old_text")).toString();
        const QString newText = a.value(QStringLiteral("new_text")).toString();
        const bool all = a.value(QStringLiteral("replace_all")).toBool(false);
        if (oldText.isEmpty()) {
            done(fail(QStringLiteral("old_text is empty")));
            return;
        }
        runJob([=](FileBackend *b) -> Result {
            QString text, err;
            if (!readText(b, path, &text, &err))
                return fail(err);
            QString from = oldText, to = newText;
            int n = int(text.count(from));
            if (n == 0 && text.contains(QLatin1String("\r\n"))) {
                // Файл с CRLF, а модель прислала LF
                from.replace(QLatin1String("\n"), QLatin1String("\r\n"));
                to.replace(QLatin1String("\n"), QLatin1String("\r\n"));
                n = int(text.count(from));
            }
            if (n == 0)
                return fail(QStringLiteral("old_text was not found in %1. Read the file again and copy the text exactly.").arg(path));
            if (n > 1 && !all)
                return fail(QStringLiteral("old_text occurs %1 times in %2. Include more surrounding lines, or set replace_all.").arg(n).arg(path));
            if (all)
                text.replace(from, to);
            else
                text.replace(text.indexOf(from), from.size(), to);
            if (!writeText(b, path, text, &err))
                return fail(err);
            return ok(QStringLiteral("Replaced %1 occurrence(s) in %2.").arg(all ? n : 1).arg(path));
        }, [path, done](const Result &r) {
            if (!r.error && g_host)
                g_host->aiFileChanged(path);
            done(r);
        });

    } else if (name == QLatin1String("create_folder")) {
        const QString path = argPath(a);
        runJob([path](FileBackend *b) -> Result {
            if (!b->createDir(path))
                return fail(QStringLiteral("Cannot create %1: %2").arg(path, b->lastError()));
            return ok(QStringLiteral("Created %1").arg(path));
        }, [path, done](const Result &r) {
            if (!r.error && g_host)
                g_host->aiFileChanged(path);
            done(r);
        });

    } else if (name == QLatin1String("delete_path")) {
        const QString path = argPath(a);
        runJob([path](FileBackend *b) -> Result {
            if (b->removeFile(path))
                return ok(QStringLiteral("Deleted file %1").arg(path));
            if (b->removeDirRecursive(path))
                return ok(QStringLiteral("Deleted folder %1").arg(path));
            return fail(QStringLiteral("Cannot delete %1: %2").arg(path, b->lastError()));
        }, [path, done](const Result &r) {
            if (!r.error && g_host)
                g_host->aiFileChanged(path);
            done(r);
        });

    } else if (name == QLatin1String("run_command")) {
        const QString command = a.value(QStringLiteral("command")).toString();
        const QString dir = a.contains(QStringLiteral("cwd")) ? resolve(a.value(QStringLiteral("cwd")).toString())
                                                              : host()->currentDirectory();
        QString program;
        const QStringList args = shellCommand(command, &program);
        runJob([dir, program, args](FileBackend *b) { return exec(b, dir, program, args, true); }, done);

    } else {
        done(fail(QStringLiteral("Unknown tool: %1").arg(name)));
    }
}

// Что показать пользователю перед изменением
void describe(const QString &name, const QJsonObject &a, QString *title, QString *details)
{
    if (isMcp(name)) {
        const McpTool *m = McpManager::instance()->findTool(name);
        *title = QCoreApplication::translate("AiTools", "Use \u201c%1\u201d of the MCP server \u201c%2\u201d")
                     .arg(m ? m->name : name, m ? m->server : QString());
        *details = QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Indented)).left(4000);
        return;
    }
    const QString path = argPath(a);
    if (name == QLatin1String("write_text_file")) {
        const QString content = a.value(QStringLiteral("content")).toString();
        *title = QCoreApplication::translate("AiTools", "Write file %1").arg(path);
        *details = QCoreApplication::translate("AiTools", "%1 lines").arg(content.count(QLatin1Char('\n')) + 1)
                   + QStringLiteral("\n") + content.left(4000);
    } else if (name == QLatin1String("replace_in_file")) {
        *title = QCoreApplication::translate("AiTools", "Edit file %1").arg(path);
        QStringList d;
        for (const QString &l : a.value(QStringLiteral("old_text")).toString().split(QLatin1Char('\n')))
            d << QStringLiteral("- ") + l;
        for (const QString &l : a.value(QStringLiteral("new_text")).toString().split(QLatin1Char('\n')))
            d << QStringLiteral("+ ") + l;
        *details = d.join(QLatin1Char('\n'));
    } else if (name == QLatin1String("create_folder")) {
        *title = QCoreApplication::translate("AiTools", "Create folder %1").arg(path);
    } else if (name == QLatin1String("delete_path")) {
        *title = QCoreApplication::translate("AiTools", "Delete %1 (with everything inside, if it is a folder)").arg(path);
    } else if (name == QLatin1String("run_command")) {
        *title = QCoreApplication::translate("AiTools", "Run a command");
        *details = a.value(QStringLiteral("command")).toString();
    } else {
        *title = name;
    }
}

} // namespace

// ---------------------------------------------------------------- API

void setHost(AiHost *h) { g_host = h; }

Policy policyFromCode(const QString &code)
{
    if (code == QLatin1String("read"))
        return Policy::ReadOnly;
    if (code == QLatin1String("all"))
        return Policy::AllowAll;
    return Policy::Ask;
}

QString policyCode(Policy p)
{
    switch (p) {
    case Policy::ReadOnly: return QStringLiteral("read");
    case Policy::AllowAll: return QStringLiteral("all");
    case Policy::Ask: break;
    }
    return QStringLiteral("ask");
}

Policy policy(const QString &settingsKey)
{
    return policyFromCode(QSettings().value(settingsKey, QStringLiteral("ask")).toString());
}

const QVector<Tool> &tools()
{
    static const QVector<Tool> list = {
        {QStringLiteral("get_state"),
         QStringLiteral("What is open in Core Code: the connection (local folder, SSH or FTP server), its root folder, "
                        "the current file, all open files and the selected text."),
         json(R"J({"type":"object","properties":{}})J"), Kind::Read},
        {QStringLiteral("list_directory"),
         QStringLiteral("List a folder on the current connection. Paths are absolute or relative to the root folder."),
         json(R"J({"type":"object","properties":{"path":{"type":"string","description":"Folder path; empty for the root"}}})J"),
         Kind::Read},
        {QStringLiteral("read_text_file"),
         QStringLiteral("Read a text file on the current connection, with line numbers. Long files are returned in parts: "
                        "use start_line to continue."),
         json(R"J({"type":"object","properties":{"path":{"type":"string"},
                  "start_line":{"type":"integer","description":"1-based, default 1"},
                  "max_lines":{"type":"integer","description":"default 1500, at most 4000"}},"required":["path"]})J"),
         Kind::Read},
        {QStringLiteral("search_text"),
         QStringLiteral("Search file contents under a folder (recursively, skipping .git and node_modules). "
                        "Returns path:line: text."),
         json(R"J({"type":"object","properties":{"query":{"type":"string"},
                  "path":{"type":"string","description":"Folder to search; empty for the root"},
                  "regex":{"type":"boolean","description":"Treat query as a regular expression (default false)"},
                  "ignore_case":{"type":"boolean","description":"default true"},
                  "max_results":{"type":"integer","description":"default 200"}},"required":["query"]})J"),
         Kind::Read},
        {QStringLiteral("git"),
         QStringLiteral("Run a read-only git command in a folder of the current connection (local folder or SSH server): "
                        "status, log, show, diff, blame, grep, ls-files, branch -a, tag, remote -v and similar. "
                        "Pass the arguments without 'git', e.g. [\"log\",\"--oneline\",\"-20\"]."),
         json(R"J({"type":"object","properties":{"args":{"type":"array","items":{"type":"string"}},
                  "path":{"type":"string","description":"Folder inside the repository; default: folder of the current file"}},
                  "required":["args"]})J"),
         Kind::Read},
        {QStringLiteral("open_in_editor"),
         QStringLiteral("Open a file in an editor tab for the user, optionally at a line."),
         json(R"J({"type":"object","properties":{"path":{"type":"string"},"line":{"type":"integer"}},"required":["path"]})J"),
         Kind::Read},
        {QStringLiteral("write_text_file"),
         QStringLiteral("Create or overwrite a text file with the given content (UTF-8). For changes to an existing file "
                        "prefer replace_in_file."),
         json(R"J({"type":"object","properties":{"path":{"type":"string"},"content":{"type":"string"}},"required":["path","content"]})J"),
         Kind::Modify},
        {QStringLiteral("replace_in_file"),
         QStringLiteral("Edit a text file: replace old_text (copied exactly from the file, with enough surrounding lines to be "
                        "unique) with new_text. Read the file first."),
         json(R"J({"type":"object","properties":{"path":{"type":"string"},"old_text":{"type":"string"},
                  "new_text":{"type":"string"},"replace_all":{"type":"boolean","description":"Replace every occurrence"}},
                  "required":["path","old_text","new_text"]})J"),
         Kind::Modify},
        {QStringLiteral("create_folder"),
         QStringLiteral("Create a folder on the current connection."),
         json(R"J({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})J"), Kind::Modify},
        {QStringLiteral("delete_path"),
         QStringLiteral("Delete a file, or a folder with everything inside it."),
         json(R"J({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})J"), Kind::Modify},
        {QStringLiteral("run_command"),
         QStringLiteral("Run a shell command where the files are: cmd.exe for a local folder on Windows, sh otherwise "
                        "(on an SSH server it runs on the server). Non-interactive (no input; prompts fail at once). "
                        "It is stopped after 60 s without any output, so long builds or tests that print progress may run longer. "
                        "Use it for builds, tests and git commands that change the repository."),
         json(R"J({"type":"object","properties":{"command":{"type":"string"},
                  "cwd":{"type":"string","description":"Working folder; default: folder of the current file"}},
                  "required":["command"]})J"),
         Kind::Modify},
    };
    return list;
}

const Tool *find(const QString &name)
{
    for (const Tool &t : tools())
        if (t.name == name)
            return &t;
    if (isMcp(name)) {
        static Tool last; // указатель живёт до следующего вызова find — этого хватает call()
        if (const McpTool *m = McpManager::instance()->findTool(name)) {
            last = fromMcp(*m);
            return &last;
        }
    }
    return nullptr;
}

QVector<Tool> toolsFor(Policy p)
{
    QVector<Tool> out;
    for (const Tool &t : tools())
        if (p != Policy::ReadOnly || t.kind == Kind::Read)
            out << t;
    for (const McpTool &m : McpManager::instance()->tools()) {
        const Tool t = fromMcp(m);
        if (p != Policy::ReadOnly || t.kind == Kind::Read)
            out << t;
    }
    return out;
}

QString displayName(const QString &toolName)
{
    static const QHash<QString, const char *> names = {
        {QStringLiteral("get_state"), QT_TRANSLATE_NOOP("AiTools", "Looking at the editor")},
        {QStringLiteral("list_directory"), QT_TRANSLATE_NOOP("AiTools", "Listing folder")},
        {QStringLiteral("read_text_file"), QT_TRANSLATE_NOOP("AiTools", "Reading file")},
        {QStringLiteral("search_text"), QT_TRANSLATE_NOOP("AiTools", "Searching")},
        {QStringLiteral("git"), QT_TRANSLATE_NOOP("AiTools", "Git")},
        {QStringLiteral("open_in_editor"), QT_TRANSLATE_NOOP("AiTools", "Opening in editor")},
        {QStringLiteral("write_text_file"), QT_TRANSLATE_NOOP("AiTools", "Writing file")},
        {QStringLiteral("replace_in_file"), QT_TRANSLATE_NOOP("AiTools", "Editing file")},
        {QStringLiteral("create_folder"), QT_TRANSLATE_NOOP("AiTools", "Creating folder")},
        {QStringLiteral("delete_path"), QT_TRANSLATE_NOOP("AiTools", "Deleting")},
        {QStringLiteral("run_command"), QT_TRANSLATE_NOOP("AiTools", "Running command")},
    };
    if (isMcp(toolName)) {
        if (const McpTool *m = McpManager::instance()->findTool(toolName))
            return QStringLiteral("%1 \u00b7 %2").arg(m->server, m->name);
    }
    const char *n = names.value(toolName, nullptr);
    return n ? QCoreApplication::translate("AiTools", n) : toolName;
}

void call(const QString &name, const QJsonObject &args, Policy pol, const Confirm &confirm, const Done &done)
{
    const Tool *t = find(name);
    if (!t) {
        done(fail(QStringLiteral("Unknown tool: %1").arg(name)));
        return;
    }
    if (!g_host) {
        done(fail(QStringLiteral("The editor is not available.")));
        return;
    }
    if (t->kind == Kind::Read || pol == Policy::AllowAll) {
        execute(name, args, done);
        return;
    }
    if (pol == Policy::ReadOnly) {
        done(fail(QStringLiteral("The user allowed the assistant to read only; changes are disabled in the settings.")));
        return;
    }
    // Правка открытого файла с несохранёнными изменениями затёрла бы их
    if ((name == QLatin1String("write_text_file") || name == QLatin1String("replace_in_file"))
        && g_host->aiIsFileDirty(argPath(args))) {
        done(fail(QStringLiteral("%1 is open in the editor with unsaved changes. Ask the user to save or close it first.")
                      .arg(argPath(args))));
        return;
    }
    QString title, details;
    describe(name, args, &title, &details);
    confirm(title, details, [name, args, done](bool allowed) {
        if (!allowed) {
            done(fail(QStringLiteral("The user declined this action. Do not retry it; ask what to do instead.")));
            return;
        }
        execute(name, args, done);
    });
}

QString contextSummary()
{
    if (!g_host)
        return QStringLiteral("(not available)");
    ToolHost *h = host();
    QStringList out;
    const QString conn = g_host->aiConnectionName();
    if (conn.isEmpty() || !h) {
        out << QStringLiteral("No connection is open (the user can connect to a local folder, SSH or FTP server).");
    } else {
        const ConnectionProfile p = h->currentProfile();
        out << QStringLiteral("Connection: %1 (%2), root folder: %3").arg(conn, p.type.isEmpty() ? QStringLiteral("local") : p.type, h->currentRoot());
        if (p.type == QLatin1String("ssh"))
            out << QStringLiteral("Paths are on the remote server (POSIX). Commands and git run on the server.");
        else if (p.type == QLatin1String("ftp"))
            out << QStringLiteral("FTP: files can be read and written, but commands and git are not available.");
        out << QStringLiteral("Current folder: %1").arg(h->currentDirectory());
    }
    const QString cur = g_host->aiCurrentFile();
    if (!cur.isEmpty())
        out << QStringLiteral("Current file: %1").arg(cur);
    const QStringList open = g_host->aiOpenFiles();
    if (!open.isEmpty())
        out << QStringLiteral("Open files: %1").arg(open.mid(0, 30).join(QStringLiteral(", ")));
    const QString sel = g_host->aiSelectedText();
    if (!sel.isEmpty())
        out << QStringLiteral("Selected text in the current file:\n```\n%1\n```").arg(sel.left(4000));
    const QString mcp = McpManager::instance()->summary();
    if (!mcp.isEmpty())
        out << QStringLiteral("Connected MCP servers (their tools are named mcp__<server>__<tool>): %1").arg(mcp);
    return out.join(QLatin1Char('\n'));
}

} // namespace AiTools
