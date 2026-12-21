#pragma once

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVector>

#include <functional>

class QNetworkAccessManager;
class QProcess;
class QTimer;

// Один внешний MCP-сервер, к которому подключается чат.
//   stdio — программа на этом компьютере (npx, uvx, python…), JSON-RPC по stdin/stdout;
//   http  — Streamable HTTP: POST на адрес, ответ JSON или поток SSE.
// Формат конфигурации совместим с claude_desktop_config.json / .mcp.json.
struct McpServerConfig
{
    QString id;                     // стабильный (UUID); ключ секретов
    QString name;                   // как показывать и как называть инструменты
    bool enabled = true;
    QString transport = QStringLiteral("stdio"); // stdio | http
    QString command;
    QStringList args;
    QString cwd;
    QStringList env;                // KEY=VALUE — хранится в SecretStore (там бывают ключи)
    QString url;
    QString token;                  // Bearer для http — в SecretStore

    static QVector<McpServerConfig> loadAll();
    static void saveAll(const QVector<McpServerConfig> &list);
    // Разбор {"mcpServers": {...}} (Claude Desktop, Claude Code, Cursor) или одного сервера
    static QVector<McpServerConfig> fromClaudeJson(const QJsonObject &root, QString *error);
    QString safeName() const;       // [a-z0-9_-] для имён инструментов
};

struct McpTool
{
    QString serverId;
    QString server;                 // имя сервера
    QString name;                   // имя у сервера
    QString fullName;               // mcp__<server>__<name> — как видит модель
    QString description;
    QJsonObject schema;
    bool readOnly = false;          // annotations.readOnlyHint
};

class McpClient : public QObject
{
    Q_OBJECT
public:
    enum State { Stopped, Starting, Ready, Failed };

    explicit McpClient(const McpServerConfig &cfg, QObject *parent = nullptr);
    ~McpClient() override;

    void start();
    void stop();
    State state() const { return m_state; }
    QString error() const { return m_error; }
    QString stderrTail() const { return m_stderr.join(QLatin1Char('\n')); }
    QString serverInfo() const { return m_serverInfo; }
    const McpServerConfig &config() const { return m_cfg; }
    const QVector<McpTool> &tools() const { return m_tools; }

    // done(isError, text): текст для модели
    void callTool(const QString &tool, const QJsonObject &args, std::function<void(bool, const QString &)> done);

signals:
    void stateChanged();

private:
    using Callback = std::function<void(bool ok, const QJsonValue &resultOrError)>;
    void request(const QString &method, const QJsonObject &params, Callback cb, int timeoutMs);
    void notify(const QString &method, const QJsonObject &params = QJsonObject());
    void send(const QJsonObject &msg);
    void handleMessage(const QJsonObject &msg);
    void handleText(const QByteArray &body, const QString &contentType);
    void onStdout();
    void setState(State s, const QString &error = QString());
    void failAll(const QString &why);
    void initialize();
    void listTools(const QString &cursor, QVector<McpTool> acc);

    McpServerConfig m_cfg;
    State m_state = Stopped;
    QString m_error;
    QString m_serverInfo;
    QStringList m_stderr;           // последние строки stderr сервера
    QVector<McpTool> m_tools;

    QProcess *m_proc = nullptr;
    QByteArray m_buf;
    QNetworkAccessManager *m_nam = nullptr;
    QString m_sessionId;
    QString m_protocol;

    struct Pending
    {
        Callback cb;
        QTimer *timer = nullptr;
    };
    QHash<int, Pending> m_pending;
    int m_nextId = 1;
    int m_generation = 0;           // перезапуск отменяет ответы старого процесса
};

// Все настроенные серверы: запуск, общий список инструментов, вызовы.
class McpManager : public QObject
{
    Q_OBJECT
public:
    static McpManager *instance();

    void reload();                                  // перечитать настройки и перезапустить
    void restart(const QString &serverId);
    QList<McpClient *> clients() const { return m_clients; }
    QVector<McpTool> tools() const;                 // инструменты готовых серверов
    const McpTool *findTool(const QString &fullName) const;
    void callTool(const QString &fullName, const QJsonObject &args, std::function<void(bool, const QString &)> done);
    QString summary() const;                        // для системной подсказки

signals:
    void changed();

private:
    explicit McpManager(QObject *parent);
    void rebuild();

    QList<McpClient *> m_clients;
    QVector<McpTool> m_cache;
};
