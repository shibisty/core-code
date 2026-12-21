#include "aisettingsdialog.h"
#include "aiclient.h"
#include "aitools.h"
#include "secretstore.h"
#include "mcpclient.h"
#include "mcpsettingsdialog.h"

#include <QComboBox>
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
