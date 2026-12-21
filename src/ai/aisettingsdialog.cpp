#include "aisettingsdialog.h"
#include "aiclient.h"
#include "aitools.h"
#include "secretstore.h"
#include "mcpclient.h"
#include "mcpsettingsdialog.h"
#include "mcpserver.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>

#include <QComboBox>
#include <QJsonArray>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

static QLabel *note(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setEnabled(false);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}

AiSettingsDialog::AiSettingsDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("AI Settings"));
    setMinimumWidth(560);
    auto *lay = new QVBoxLayout(this);
    auto *form = new QFormLayout;

    m_provider = new QComboBox(this);
    m_provider->addItem(QStringLiteral("Claude (Anthropic)"), QStringLiteral("anthropic"));
    m_provider->addItem(tr("OpenAI-compatible: OpenAI, OpenRouter, Ollama, LM Studio…"), QStringLiteral("openai"));
    form->addRow(tr("Service:"), m_provider);

    auto *urlRow = new QHBoxLayout;
    m_baseUrl = new QLineEdit(this);
    urlRow->addWidget(m_baseUrl, 1);
    auto *presets = new QToolButton(this);
    presets->setText(tr("Presets"));
    presets->setPopupMode(QToolButton::InstantPopup);
    auto *pm = new QMenu(presets);
    const struct { const char *name; const char *url; } list[] = {
        {"OpenAI", "https://api.openai.com/v1"},
        {"OpenRouter", "https://openrouter.ai/api/v1"},
        {QT_TR_NOOP("Ollama (this computer)"), "http://localhost:11434/v1"},
        {QT_TR_NOOP("LM Studio (this computer)"), "http://localhost:1234/v1"},
    };
    for (const auto &p : list) {
        pm->addAction(tr(p.name), this, [this, url = QString::fromLatin1(p.url)] {
            m_provider->setCurrentIndex(1);
            m_baseUrl->setText(url);
            saveProvider();
            refreshModels();
        });
    }
    presets->setMenu(pm);
    urlRow->addWidget(presets);
    form->addRow(tr("API address:"), urlRow);

    m_key = new QLineEdit(this);
    m_key->setEchoMode(QLineEdit::Password);
    m_key->setPlaceholderText(SecretStore::isAvailable() ? tr("stored in %1").arg(SecretStore::backendName())
                                                         : tr("stored in the settings file (no secure storage on this system)"));
    form->addRow(tr("API key:"), m_key);

    auto *modelRow = new QHBoxLayout;
    m_model = new QComboBox(this);
    m_model->setEditable(true);
    m_model->setMinimumWidth(260);
    modelRow->addWidget(m_model, 1);
    auto *reload = new QPushButton(tr("Load list"), this);
    connect(reload, &QPushButton::clicked, this, &AiSettingsDialog::refreshModels);
    modelRow->addWidget(reload);
    form->addRow(tr("Model:"), modelRow);
    m_modelStatus = note(QString(), this);
    form->addRow(QString(), m_modelStatus);

    auto *maxTok = new QSpinBox(this);
    maxTok->setRange(256, 128000);
    maxTok->setSingleStep(1024);
    maxTok->setValue(AiConfig::load().maxTokens);
    connect(maxTok, &QSpinBox::valueChanged, this, [](int v) { QSettings().setValue(QStringLiteral("ai/maxTokens"), v); });
    form->addRow(tr("Answer length, tokens:"), maxTok);

    auto *perm = new QComboBox(this);
    perm->addItem(tr("Read only: never change anything"), QStringLiteral("read"));
    perm->addItem(tr("Ask before every change"), QStringLiteral("ask"));
    perm->addItem(tr("Allow everything without asking"), QStringLiteral("all"));
    perm->setCurrentIndex(qMax(0, perm->findData(AiTools::policyCode(AiTools::policy()))));
    connect(perm, &QComboBox::currentIndexChanged, this,
            [perm] { QSettings().setValue(QStringLiteral("ai/permissions"), perm->currentData().toString()); });
    form->addRow(tr("AI permissions:"), perm);
    lay->addLayout(form);
    lay->addWidget(note(tr("Changes are writing and editing files, creating and deleting, and running commands. "
                           "Reading files, searching and read-only git commands never ask."), this));

    // ---- MCP
    auto *mcpRow = new QHBoxLayout;
    auto *mcpState = new QLabel(this);
    auto updateMcp = [mcpState] {
        int servers = 0, ready = 0, tools = 0;
        for (McpClient *c : McpManager::instance()->clients()) {
            if (!c->config().enabled)
                continue;
            ++servers;
            if (c->state() == McpClient::Ready) {
                ++ready;
                tools += int(c->tools().size());
            }
        }
        mcpState->setText(servers == 0 ? tr("MCP servers: none")
                                       : tr("MCP servers: %1 of %2 connected, %3 tools").arg(ready).arg(servers).arg(tools));
    };
    updateMcp();
    connect(McpManager::instance(), &McpManager::changed, mcpState, updateMcp);
    mcpRow->addWidget(mcpState, 1);
    auto *mcpButton = new QPushButton(tr("MCP Servers…"), this);
    connect(mcpButton, &QPushButton::clicked, this, [this] { McpSettingsDialog(this).exec(); });
    mcpRow->addWidget(mcpButton);
    lay->addLayout(mcpRow);

    // ---- наш MCP-сервер: Claude Code и др. работают с файлами текущего подключения
    auto *srvHead = new QLabel(QStringLiteral("<b>%1</b>").arg(tr("MCP server for Claude Code, Cursor and others").toHtmlEscaped()), this);
    lay->addWidget(srvHead);
    lay->addWidget(note(tr("Lets an external AI client work with the files of the current connection through Core Code: "
                           "on an SSH connection it reads, searches and edits code on the server, and runs git and commands "
                           "there. Listens only on this computer (127.0.0.1) and requires the key below."), this));
    auto *srvEnable = new QCheckBox(tr("Turn on the MCP server"), this);
    srvEnable->setChecked(McpServer::enabled());
    lay->addWidget(srvEnable);
    auto *srvForm = new QFormLayout;
    auto *srvAddress = new QLineEdit(this);
    srvAddress->setReadOnly(true);
    srvForm->addRow(tr("Address:"), srvAddress);
    auto *srvPort = new QSpinBox(this);
    srvPort->setRange(1024, 65000);
    srvPort->setValue(McpServer::preferredPort());
    srvForm->addRow(tr("Port:"), srvPort);
    auto *tokRow = new QHBoxLayout;
    auto *srvToken = new QLineEdit(McpServer::token(), this);
    srvToken->setReadOnly(true);
    srvToken->setEchoMode(QLineEdit::Password);
    tokRow->addWidget(srvToken, 1);
    auto *showTok = new QToolButton(this);
    showTok->setText(tr("Show"));
    showTok->setCheckable(true);
    connect(showTok, &QToolButton::toggled, this, [srvToken](bool on) { srvToken->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password); });
    tokRow->addWidget(showTok);
    auto *newTok = new QToolButton(this);
    newTok->setText(tr("New key"));
    newTok->setToolTip(tr("The old key stops working: update the clients"));
    connect(newTok, &QToolButton::clicked, this, [srvToken] {
        McpServer::regenerateToken();
        srvToken->setText(McpServer::token());
    });
    tokRow->addWidget(newTok);
    srvForm->addRow(tr("Key:"), tokRow);
    auto *srvPerm = new QComboBox(this);
    srvPerm->addItem(tr("Read only: never change anything"), QStringLiteral("read"));
    srvPerm->addItem(tr("Ask before every change"), QStringLiteral("ask"));
    srvPerm->addItem(tr("Allow everything without asking"), QStringLiteral("all"));
    srvPerm->setCurrentIndex(qMax(0, srvPerm->findData(AiTools::policyCode(AiTools::policy(QStringLiteral("mcpServer/permissions")))))); 
    connect(srvPerm, &QComboBox::currentIndexChanged, this,
            [srvPerm] { QSettings().setValue(QStringLiteral("mcpServer/permissions"), srvPerm->currentData().toString()); });
    srvForm->addRow(tr("Client permissions:"), srvPerm);
    lay->addLayout(srvForm);

    auto *copyRow = new QHBoxLayout;
    auto *copyClaude = new QPushButton(tr("Copy command for Claude Code"), this);
    copyClaude->setToolTip(tr("claude mcp add … — run it in a terminal once"));
    auto *copyJson = new QPushButton(tr("Copy JSON (Claude Desktop, Cursor)"), this);
    copyJson->setToolTip(tr("For mcpServers in claude_desktop_config.json, ~/.cursor/mcp.json: "
                            "starts “SshEditor --mcp”, a bridge to the running app"));
    copyRow->addWidget(copyClaude);
    copyRow->addWidget(copyJson);
    copyRow->addStretch(1);
    lay->addLayout(copyRow);
    auto *srvState = note(QString(), this);
    lay->addWidget(srvState);

    auto updateServer = [srvAddress, srvState, copyClaude, copyJson] {
        McpServer *srv = McpServer::instance();
        srvAddress->setText(srv->isRunning() ? srv->endpoint() : tr("(off)"));
        copyClaude->setEnabled(srv->isRunning());
        copyJson->setEnabled(srv->isRunning());
        srvState->setText(srv->isRunning() ? tr("Running.") : QString());
    };
    updateServer();
    connect(McpServer::instance(), &McpServer::stateChanged, this, updateServer);
    connect(McpServer::instance(), &McpServer::requestHandled, srvState,
            [srvState](const QString &client, const QString &method, const QString &tool) {
        srvState->setText(tr("Last request: %1 — %2").arg(client, tool.isEmpty() ? method : tool));
    });
    connect(srvEnable, &QCheckBox::toggled, this, [this, srvEnable](bool on) {
        McpServer::setEnabled(on);
        QString err;
        if (on && !McpServer::instance()->start(&err)) {
            QMessageBox::warning(this, tr("MCP server"), tr("Cannot start the MCP server: %1").arg(err));
            srvEnable->setChecked(false);
            McpServer::setEnabled(false);
        } else if (!on) {
            McpServer::instance()->stop();
        }
    });
    connect(srvPort, &QSpinBox::editingFinished, this, [srvPort] {
        McpServer::setPreferredPort(quint16(srvPort->value()));
        McpServer *srv = McpServer::instance();
        if (srv->isRunning() && srv->port() != srvPort->value()) {
            srv->stop();
            srv->start();
        }
    });
    connect(copyClaude, &QPushButton::clicked, this, [] {
        QApplication::clipboard()->setText(
            QStringLiteral("claude mcp add --transport http corecode %1 --header \"Authorization: Bearer %2\"")
                .arg(McpServer::instance()->endpoint(), McpServer::token()));
    });
    connect(copyJson, &QPushButton::clicked, this, [] {
        const QJsonObject cfg{{QStringLiteral("mcpServers"),
                               QJsonObject{{QStringLiteral("corecode"),
                                            QJsonObject{{QStringLiteral("command"), QDir::toNativeSeparators(QCoreApplication::applicationFilePath())},
                                                        {QStringLiteral("args"), QJsonArray{QStringLiteral("--mcp")}}}}}}};
        QApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(cfg).toJson(QJsonDocument::Indented)));
    });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        saveProvider();
        accept();
    });
    lay->addWidget(buttons);

    connect(m_provider, &QComboBox::currentIndexChanged, this, [this] {
        if (m_loading)
            return;
        QSettings().setValue(QStringLiteral("ai/provider"), m_provider->currentData().toString());
        loadProvider();
    });
    connect(m_baseUrl, &QLineEdit::editingFinished, this, &AiSettingsDialog::saveProvider);
    connect(m_key, &QLineEdit::editingFinished, this, &AiSettingsDialog::saveProvider);
    connect(m_model, &QComboBox::currentTextChanged, this, [this] {
        if (!m_loading)
            saveProvider();
    });
    loadProvider();
}

void AiSettingsDialog::loadProvider()
{
    m_loading = true;
    const AiConfig c = AiConfig::load();
    m_provider->setCurrentIndex(qMax(0, m_provider->findData(c.provider)));
    m_baseUrl->setText(c.baseUrl);
    m_baseUrl->setPlaceholderText(AiConfig::defaultBaseUrl(c.provider));
    m_key->setText(c.apiKey);
    m_model->clear();
    if (c.provider == QLatin1String("anthropic"))
        m_model->addItems({QStringLiteral("claude-sonnet-5-5"), QStringLiteral("claude-opus-5-5"), QStringLiteral("claude-haiku-5-5")});
    if (!c.model.isEmpty() && m_model->findText(c.model) < 0)
        m_model->insertItem(0, c.model);
    m_model->setCurrentText(c.effectiveModel());
    m_modelStatus->setText(c.provider == QLatin1String("anthropic")
                               ? tr("Get a key in the Anthropic Console (API Keys). “Load list” shows every model available to you.")
                               : tr("Ollama and LM Studio need no key. The model must support tool calling."));
    m_loading = false;
}

void AiSettingsDialog::saveProvider()
{
    if (m_loading)
        return;
    AiConfig c = AiConfig::load();
    c.provider = m_provider->currentData().toString();
    c.baseUrl = m_baseUrl->text().trimmed();
    c.apiKey = m_key->text().trimmed();
    c.model = m_model->currentText().trimmed();
    c.save();
}

void AiSettingsDialog::refreshModels()
{
    saveProvider();
    const AiConfig c = AiConfig::load();
    m_modelStatus->setText(tr("Loading the list of models…"));
    AiStream::fetchModels(c, this, [this](const QStringList &ids, const QString &err) {
        if (ids.isEmpty()) {
            m_modelStatus->setText(tr("Could not get the list: %1").arg(err.isEmpty() ? tr("empty answer") : err));
            return;
        }
        m_loading = true;
        const QString cur = m_model->currentText();
        m_model->clear();
        m_model->addItems(ids);
        m_model->setCurrentText(cur.isEmpty() ? ids.first() : cur);
        m_loading = false;
        saveProvider();
        m_modelStatus->setText(tr("Models: %1").arg(ids.size()));
    });
}
