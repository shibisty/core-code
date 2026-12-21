#include "mcpclient.h"
#include "secretstore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>

namespace {

constexpr int kInitTimeoutMs = 30000;
constexpr int kListTimeoutMs = 30000;
constexpr int kCallTimeoutMs = 120000;
constexpr int kMaxStderrLines = 40;
const char kProtocolVersion[] = "2025-06-18";

QString secretKey(const QString &id) { return QStringLiteral("mcp/") + id; }

QString compactJson(const QJsonValue &v)
{
    if (v.isObject())
        return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    if (v.isArray())
        return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    return v.toVariant().toString();
}

QString rpcError(const QJsonValue &err)
{
    const QJsonObject o = err.toObject();
    if (o.isEmpty())
        return err.toString();
    QString s = o.value(QStringLiteral("message")).toString();
    if (o.contains(QStringLiteral("code")))
        s += QStringLiteral(" (code %1)").arg(o.value(QStringLiteral("code")).toInt());
    return s;
}

} // namespace

// ================================================================ McpServerConfig

QString McpServerConfig::safeName() const
{
    QString s = name.toLower();
    s.replace(QRegularExpression(QStringLiteral("[^a-z0-9_-]+")), QStringLiteral("_"));
    s = s.left(20);
    return s.isEmpty() ? QStringLiteral("server") : s;
}

QVector<McpServerConfig> McpServerConfig::loadAll()
{
    QVector<McpServerConfig> out;
    QSettings s;
    const QJsonArray arr = QJsonDocument::fromJson(s.value(QStringLiteral("mcp/servers")).toByteArray()).array();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        McpServerConfig c;
        c.id = o.value(QStringLiteral("id")).toString();
        c.name = o.value(QStringLiteral("name")).toString();
        c.enabled = o.value(QStringLiteral("enabled")).toBool(true);
        c.transport = o.value(QStringLiteral("transport")).toString(QStringLiteral("stdio"));
        c.command = o.value(QStringLiteral("command")).toString();
        for (const QJsonValue &a : o.value(QStringLiteral("args")).toArray())
            c.args << a.toString();
        c.cwd = o.value(QStringLiteral("cwd")).toString();
        c.url = o.value(QStringLiteral("url")).toString();
        if (c.id.isEmpty())
            c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        // Секреты: переменные окружения и токен
        bool found = false;
        QString secret = SecretStore::isAvailable() ? SecretStore::get(secretKey(c.id), &found) : QString();
        if (!found)
            secret = s.value(QStringLiteral("mcp/secrets/") + c.id).toString();
        const QJsonObject so = QJsonDocument::fromJson(secret.toUtf8()).object();
        for (const QJsonValue &e : so.value(QStringLiteral("env")).toArray())
            c.env << e.toString();
        c.token = so.value(QStringLiteral("token")).toString();
        out << c;
    }
    return out;
}

void McpServerConfig::saveAll(const QVector<McpServerConfig> &list)
{
    QSettings s;
    // Секреты удалённых серверов не оставляем
    const QVector<McpServerConfig> old = loadAll();
    for (const McpServerConfig &o : old) {
        bool kept = false;
        for (const McpServerConfig &c : list)
            kept = kept || c.id == o.id;
        if (!kept) {
            SecretStore::remove(secretKey(o.id));
            s.remove(QStringLiteral("mcp/secrets/") + o.id);
        }
    }
    QJsonArray arr;
    for (McpServerConfig c : list) {
        if (c.id.isEmpty())
            c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        arr.append(QJsonObject{{QStringLiteral("id"), c.id},
                               {QStringLiteral("name"), c.name},
                               {QStringLiteral("enabled"), c.enabled},
                               {QStringLiteral("transport"), c.transport},
                               {QStringLiteral("command"), c.command},
                               {QStringLiteral("args"), QJsonArray::fromStringList(c.args)},
                               {QStringLiteral("cwd"), c.cwd},
                               {QStringLiteral("url"), c.url}});
        const QString secret = (c.env.isEmpty() && c.token.isEmpty())
            ? QString()
            : QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("env"), QJsonArray::fromStringList(c.env)},
                                                          {QStringLiteral("token"), c.token}})
                                    .toJson(QJsonDocument::Compact));
        if (SecretStore::isAvailable() && SecretStore::set(secretKey(c.id), secret))
            s.remove(QStringLiteral("mcp/secrets/") + c.id);
        else if (secret.isEmpty())
            s.remove(QStringLiteral("mcp/secrets/") + c.id);
        else
            s.setValue(QStringLiteral("mcp/secrets/") + c.id, secret); // нет хранилища — запасной вариант
    }
    s.setValue(QStringLiteral("mcp/servers"), QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

QVector<McpServerConfig> McpServerConfig::fromClaudeJson(const QJsonObject &root, QString *error)
{
    QVector<McpServerConfig> out;
    QJsonObject servers = root.value(QStringLiteral("mcpServers")).toObject();
    if (servers.isEmpty())
        servers = root.value(QStringLiteral("servers")).toObject(); // VS Code
    if (servers.isEmpty()) {
        if (error)
            *error = QCoreApplication::translate("Mcp", "No \"mcpServers\" section in this JSON.");
        return out;
    }
    for (auto it = servers.begin(); it != servers.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        McpServerConfig c;
        c.name = it.key();
        c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        c.enabled = !o.value(QStringLiteral("disabled")).toBool(false);
        if (o.contains(QStringLiteral("url"))) {
            c.transport = QStringLiteral("http");
            c.url = o.value(QStringLiteral("url")).toString();
            const QJsonObject headers = o.value(QStringLiteral("headers")).toObject();
            QString auth = headers.value(QStringLiteral("Authorization")).toString();
            if (auth.startsWith(QLatin1String("Bearer "), Qt::CaseInsensitive))
                c.token = auth.mid(7).trimmed();
        } else {
            c.command = o.value(QStringLiteral("command")).toString();
            for (const QJsonValue &a : o.value(QStringLiteral("args")).toArray())
                c.args << a.toString();
            c.cwd = o.value(QStringLiteral("cwd")).toString();
            const QJsonObject env = o.value(QStringLiteral("env")).toObject();
            for (auto e = env.begin(); e != env.end(); ++e)
                c.env << e.key() + QLatin1Char('=') + e.value().toVariant().toString();
        }
        out << c;
    }
    return out;
}

// ================================================================ McpClient

McpClient::McpClient(const McpServerConfig &cfg, QObject *parent) : QObject(parent), m_cfg(cfg) {}

McpClient::~McpClient()
{
    stop();
}

void McpClient::setState(State s, const QString &error)
{
    m_state = s;
    m_error = error;
    emit stateChanged();
}

void McpClient::failAll(const QString &why)
{
    const auto pending = m_pending;
    m_pending.clear();
    for (const Pending &p : pending) {
        if (p.timer)
            p.timer->deleteLater();
        p.cb(false, why);
    }
}

void McpClient::stop()
{
    ++m_generation;
    failAll(QStringLiteral("MCP server stopped"));
    if (m_proc) {
        m_proc->disconnect(this);
        m_proc->closeWriteChannel();
        if (!m_proc->waitForFinished(1500)) {
            m_proc->kill();
            m_proc->waitForFinished(1500);
        }
        m_proc->deleteLater();
        m_proc = nullptr;
    }
    m_buf.clear();
    m_sessionId.clear();
    m_tools.clear();
    if (m_state != Stopped)
        setState(Stopped);
}

void McpClient::start()
{
    stop();
    m_stderr.clear();
    m_serverInfo.clear();
    setState(Starting);

    if (m_cfg.transport == QLatin1String("http")) {
        if (!m_nam)
            m_nam = new QNetworkAccessManager(this);
        if (QUrl(m_cfg.url).scheme().isEmpty()) {
            setState(Failed, tr("No server address."));
            return;
        }
        initialize();
        return;
    }

    // ---- stdio
    QString program = m_cfg.command.trimmed();
    QStringList args = m_cfg.args;
    if (program.isEmpty()) {
        setState(Failed, tr("No command to start the server."));
        return;
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const QString &kv : m_cfg.env) {
        const int eq = kv.indexOf(QLatin1Char('='));
        if (eq > 0)
            env.insert(kv.left(eq).trimmed(), kv.mid(eq + 1));
    }
#ifdef Q_OS_WIN
    // npx, uvx и т. п. на Windows — это .cmd: QProcess напрямую их не запустит
    QString found = QStandardPaths::findExecutable(program);
    if (found.isEmpty()) {
        for (const char *ext : {".cmd", ".bat", ".exe"}) {
            found = QStandardPaths::findExecutable(program + QLatin1String(ext));
            if (!found.isEmpty())
                break;
        }
    }
    if (found.endsWith(QLatin1String(".cmd"), Qt::CaseInsensitive) || found.endsWith(QLatin1String(".bat"), Qt::CaseInsensitive)) {
        args.prepend(found);
        args.prepend(QStringLiteral("/c"));
        program = env.value(QStringLiteral("ComSpec"), QStringLiteral("cmd.exe"));
    } else if (!found.isEmpty()) {
        program = found;
    }
#endif
    m_proc = new QProcess(this);
    m_proc->setProcessEnvironment(env);
    if (!m_cfg.cwd.isEmpty())
        m_proc->setWorkingDirectory(m_cfg.cwd);
    const int gen = m_generation;
    connect(m_proc, &QProcess::readyReadStandardOutput, this, &McpClient::onStdout);
    connect(m_proc, &QProcess::readyReadStandardError, this, [this] {
        const QStringList lines = QString::fromUtf8(m_proc->readAllStandardError()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &l : lines)
            m_stderr << l.trimmed();
        while (m_stderr.size() > kMaxStderrLines)
            m_stderr.removeFirst();
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this, gen](QProcess::ProcessError e) {
        if (gen != m_generation || e != QProcess::FailedToStart)
            return;
        const QString why = tr("Cannot start \"%1\": %2").arg(m_cfg.command, m_proc->errorString());
        failAll(why);
        setState(Failed, why);
    });
    connect(m_proc, &QProcess::finished, this, [this, gen](int code, QProcess::ExitStatus) {
        if (gen != m_generation)
            return;
        const QString why = tr("The server exited (code %1).").arg(code);
        failAll(why);
        m_tools.clear();
        setState(Failed, why);
    });
    m_proc->start(program, args);
    initialize();
}

void McpClient::initialize()
{
    const QJsonObject params{
        {QStringLiteral("protocolVersion"), QLatin1String(kProtocolVersion)},
        {QStringLiteral("capabilities"), QJsonObject()},
        {QStringLiteral("clientInfo"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Core Code")},
                                                   {QStringLiteral("version"), QCoreApplication::applicationVersion()}}}};
    request(QStringLiteral("initialize"), params, [this](bool ok, const QJsonValue &r) {
        if (!ok) {
            if (m_state != Failed)
                setState(Failed, tr("Initialization failed: %1").arg(r.toString()));
            return;
        }
        const QJsonObject res = r.toObject();
        m_protocol = res.value(QStringLiteral("protocolVersion")).toString();
        const QJsonObject info = res.value(QStringLiteral("serverInfo")).toObject();
        m_serverInfo = (info.value(QStringLiteral("name")).toString() + QLatin1Char(' ')
                        + info.value(QStringLiteral("version")).toString()).trimmed();
        notify(QStringLiteral("notifications/initialized"));
        listTools(QString(), {});
    }, kInitTimeoutMs);
}

void McpClient::listTools(const QString &cursor, QVector<McpTool> acc)
{
    QJsonObject params;
    if (!cursor.isEmpty())
        params.insert(QStringLiteral("cursor"), cursor);
    request(QStringLiteral("tools/list"), params, [this, acc](bool ok, const QJsonValue &r) mutable {
        if (!ok) {
            setState(Failed, tr("Cannot list tools: %1").arg(r.toString()));
            return;
        }
        const QJsonObject res = r.toObject();
        for (const QJsonValue &v : res.value(QStringLiteral("tools")).toArray()) {
            const QJsonObject t = v.toObject();
            McpTool tool;
            tool.serverId = m_cfg.id;
            tool.server = m_cfg.name;
            tool.name = t.value(QStringLiteral("name")).toString();
            if (tool.name.isEmpty())
                continue;
            QString n = tool.name;
            n.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QStringLiteral("_"));
            tool.fullName = (QStringLiteral("mcp__") + m_cfg.safeName() + QStringLiteral("__") + n).left(64);
            tool.description = t.value(QStringLiteral("description")).toString();
            tool.schema = t.value(QStringLiteral("inputSchema")).toObject();
            if (tool.schema.isEmpty())
                tool.schema = QJsonObject{{QStringLiteral("type"), QStringLiteral("object")}, {QStringLiteral("properties"), QJsonObject()}};
            tool.readOnly = t.value(QStringLiteral("annotations")).toObject().value(QStringLiteral("readOnlyHint")).toBool(false);
            acc << tool;
        }
        const QString next = res.value(QStringLiteral("nextCursor")).toString();
        if (!next.isEmpty() && acc.size() < 1000) {
            listTools(next, acc);
            return;
        }
        m_tools = acc;
        setState(Ready);
    }, kListTimeoutMs);
}

void McpClient::callTool(const QString &tool, const QJsonObject &args, std::function<void(bool, const QString &)> done)
{
    if (m_state != Ready) {
        done(true, tr("MCP server \"%1\" is not connected: %2").arg(m_cfg.name, m_error.isEmpty() ? tr("starting") : m_error));
        return;
    }
    request(QStringLiteral("tools/call"),
            QJsonObject{{QStringLiteral("name"), tool}, {QStringLiteral("arguments"), args}},
            [done](bool ok, const QJsonValue &r) {
        if (!ok) {
            done(true, r.toString());
            return;
        }
        const QJsonObject res = r.toObject();
        QStringList parts;
        for (const QJsonValue &v : res.value(QStringLiteral("content")).toArray()) {
            const QJsonObject c = v.toObject();
            const QString type = c.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("text")) {
                parts << c.value(QStringLiteral("text")).toString();
            } else if (type == QLatin1String("resource")) {
                const QJsonObject r2 = c.value(QStringLiteral("resource")).toObject();
                parts << (r2.contains(QStringLiteral("text")) ? r2.value(QStringLiteral("text")).toString()
                                                               : QStringLiteral("[resource %1]").arg(r2.value(QStringLiteral("uri")).toString()));
            } else if (type == QLatin1String("resource_link")) {
                parts << QStringLiteral("[resource %1]").arg(c.value(QStringLiteral("uri")).toString());
            } else {
                parts << QStringLiteral("[%1 content]").arg(type);
            }
        }
        if (parts.isEmpty() && res.contains(QStringLiteral("structuredContent")))
            parts << compactJson(res.value(QStringLiteral("structuredContent")));
        done(res.value(QStringLiteral("isError")).toBool(false), parts.join(QLatin1Char('\n')));
    }, kCallTimeoutMs);
}

// ---------------------------------------------------------------- JSON-RPC

void McpClient::request(const QString &method, const QJsonObject &params, Callback cb, int timeoutMs)
{
    const int id = m_nextId++;
    Pending p;
    p.cb = std::move(cb);
    p.timer = new QTimer(this);
    p.timer->setSingleShot(true);
    connect(p.timer, &QTimer::timeout, this, [this, id, method] {
        auto it = m_pending.find(id);
        if (it == m_pending.end())
            return;
        Pending pp = it.value();
        m_pending.erase(it);
        pp.timer->deleteLater();
        pp.cb(false, tr("%1: no answer from the server (timeout)").arg(method));
    });
    p.timer->start(timeoutMs);
    m_pending.insert(id, p);
    QJsonObject msg{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), id},
                    {QStringLiteral("method"), method}};
    if (!params.isEmpty() || method == QLatin1String("tools/list"))
        msg.insert(QStringLiteral("params"), params);
    send(msg);
}

void McpClient::notify(const QString &method, const QJsonObject &params)
{
    QJsonObject msg{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("method"), method}};
    if (!params.isEmpty())
        msg.insert(QStringLiteral("params"), params);
    send(msg);
}

void McpClient::send(const QJsonObject &msg)
{
    const QByteArray body = QJsonDocument(msg).toJson(QJsonDocument::Compact);
    if (m_cfg.transport != QLatin1String("http")) {
        if (m_proc)
            m_proc->write(body + '\n');
        return;
    }

    QNetworkRequest req{QUrl(m_cfg.url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json, text/event-stream");
    if (!m_cfg.token.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + m_cfg.token.toUtf8());
    if (!m_sessionId.isEmpty())
        req.setRawHeader("Mcp-Session-Id", m_sessionId.toUtf8());
    if (!m_protocol.isEmpty())
        req.setRawHeader("MCP-Protocol-Version", m_protocol.toUtf8());
    req.setTransferTimeout(kCallTimeoutMs);
    QNetworkReply *reply = m_nam->post(req, body);
    const int gen = m_generation;
    const QJsonValue id = msg.value(QStringLiteral("id"));
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen, id] {
        reply->deleteLater();
        if (gen != m_generation)
            return;
        const QByteArray sid = reply->rawHeader("Mcp-Session-Id");
        if (!sid.isEmpty())
            m_sessionId = QString::fromUtf8(sid);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray data = reply->readAll();
        if (reply->error() != QNetworkReply::NoError || status >= 400) {
            if (id.isDouble()) {
                auto it = m_pending.find(id.toInt());
                if (it != m_pending.end()) {
                    Pending p = it.value();
                    m_pending.erase(it);
                    p.timer->deleteLater();
                    QString why = status ? QStringLiteral("HTTP %1").arg(status) : reply->errorString();
                    if (!data.isEmpty())
                        why += QStringLiteral(": ") + QString::fromUtf8(data.left(300)).trimmed();
                    p.cb(false, why);
                }
            }
            return;
        }
        handleText(data, reply->header(QNetworkRequest::ContentTypeHeader).toString());
    });
}

void McpClient::handleText(const QByteArray &body, const QString &contentType)
{
    if (contentType.contains(QLatin1String("text/event-stream"))) {
        // SSE: события через пустую строку, полезная нагрузка — строки "data:"
        QByteArray text = body;
        text.replace("\r\n", "\n");
        QByteArray data;
        for (const QByteArray &line : text.split('\n')) {
            if (line.startsWith("data:")) {
                data += line.mid(5).trimmed();
            } else if (line.isEmpty() && !data.isEmpty()) {
                handleMessage(QJsonDocument::fromJson(data).object());
                data.clear();
            }
        }
        if (!data.isEmpty())
            handleMessage(QJsonDocument::fromJson(data).object());
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (doc.isArray()) {
        for (const QJsonValue &v : doc.array())
            handleMessage(v.toObject());
    } else if (doc.isObject()) {
        handleMessage(doc.object());
    }
}

void McpClient::onStdout()
{
    m_buf += m_proc->readAllStandardOutput();
    int nl;
    while ((nl = m_buf.indexOf('\n')) >= 0) {
        const QByteArray line = m_buf.left(nl).trimmed();
        m_buf.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
        if (err.error != QJsonParseError::NoError) {
            // Сервер печатает в stdout не JSON (логи) — показываем как stderr
            m_stderr << QString::fromUtf8(line.left(500));
            while (m_stderr.size() > kMaxStderrLines)
                m_stderr.removeFirst();
            continue;
        }
        if (doc.isArray()) {
            for (const QJsonValue &v : doc.array())
                handleMessage(v.toObject());
        } else {
            handleMessage(doc.object());
        }
    }
}

void McpClient::handleMessage(const QJsonObject &msg)
{
    if (msg.isEmpty())
        return;
    const QJsonValue id = msg.value(QStringLiteral("id"));
    const QString method = msg.value(QStringLiteral("method")).toString();

    if (!method.isEmpty()) {
        if (id.isUndefined() || id.isNull()) {
            // Уведомление сервера
            if (method == QLatin1String("notifications/tools/list_changed") && m_state == Ready)
                listTools(QString(), {});
            return;
        }
        // Запрос сервера к нам: ping поддерживаем, остальное (sampling, roots…) — нет
        QJsonObject reply{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), id}};
        if (method == QLatin1String("ping"))
            reply.insert(QStringLiteral("result"), QJsonObject());
        else
            reply.insert(QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), -32601},
                                                             {QStringLiteral("message"), QStringLiteral("Method not supported by Core Code")}});
        send(reply);
        return;
    }

    auto it = m_pending.find(id.toInt(-1));
    if (it == m_pending.end())
        return;
    Pending p = it.value();
    m_pending.erase(it);
    p.timer->deleteLater();
    if (msg.contains(QStringLiteral("error")))
        p.cb(false, rpcError(msg.value(QStringLiteral("error"))));
    else
        p.cb(true, msg.value(QStringLiteral("result")));
}

// ================================================================ McpManager

McpManager::McpManager(QObject *parent) : QObject(parent) {}

McpManager *McpManager::instance()
{
    static QPointer<McpManager> inst;
    if (!inst)
        inst = new McpManager(qApp);
    return inst;
}

void McpManager::reload()
{
    qDeleteAll(m_clients);
    m_clients.clear();
    for (const McpServerConfig &c : McpServerConfig::loadAll()) {
        auto *client = new McpClient(c, this);
        connect(client, &McpClient::stateChanged, this, &McpManager::rebuild);
        m_clients << client;
        if (c.enabled)
            client->start();
    }
    rebuild();
}

void McpManager::restart(const QString &serverId)
{
    for (McpClient *c : std::as_const(m_clients))
        if (c->config().id == serverId)
            c->start();
}

void McpManager::rebuild()
{
    m_cache.clear();
    QSet<QString> seen;
    for (McpClient *c : std::as_const(m_clients)) {
        if (c->state() != McpClient::Ready)
            continue;
        for (const McpTool &t : c->tools()) {
            if (seen.contains(t.fullName))
                continue; // два сервера с одинаковым коротким именем — второй не показываем
            seen.insert(t.fullName);
            m_cache << t;
        }
    }
    emit changed();
}

QVector<McpTool> McpManager::tools() const
{
    return m_cache;
}

const McpTool *McpManager::findTool(const QString &fullName) const
{
    for (const McpTool &t : m_cache)
        if (t.fullName == fullName)
            return &t;
    return nullptr;
}

void McpManager::callTool(const QString &fullName, const QJsonObject &args, std::function<void(bool, const QString &)> done)
{
    const McpTool *t = findTool(fullName);
    if (!t) {
        done(true, tr("MCP tool %1 is not available (server disconnected?)").arg(fullName));
        return;
    }
    for (McpClient *c : std::as_const(m_clients)) {
        if (c->config().id == t->serverId) {
            c->callTool(t->name, args, std::move(done));
            return;
        }
    }
    done(true, tr("MCP server not found"));
}

QString McpManager::summary() const
{
    QStringList parts;
    for (McpClient *c : m_clients) {
        if (c->state() == McpClient::Ready)
            parts << QStringLiteral("%1 (%2 tools)").arg(c->config().name).arg(c->tools().size());
    }
    return parts.join(QStringLiteral(", "));
}
