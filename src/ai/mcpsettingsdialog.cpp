#include "mcpsettingsdialog.h"
#include "secretstore.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace {

// Командная строка <-> программа + аргументы (кавычки как в shell)
QString joinCommand(const QString &program, const QStringList &args)
{
    QStringList parts{program};
    for (const QString &a : args)
        parts << ((a.contains(QLatin1Char(' ')) || a.isEmpty()) ? QLatin1Char('"') + a + QLatin1Char('"') : a);
    return parts.join(QLatin1Char(' '));
}

QString claudeDesktopConfigPath()
{
#if defined(Q_OS_WIN)
    return qEnvironmentVariable("APPDATA") + QStringLiteral("/Claude/claude_desktop_config.json");
#elif defined(Q_OS_MACOS)
    return QDir::homePath() + QStringLiteral("/Library/Application Support/Claude/claude_desktop_config.json");
#else
    return QDir::homePath() + QStringLiteral("/.config/Claude/claude_desktop_config.json");
#endif
}

} // namespace

// ================================================================ McpSettingsDialog

McpSettingsDialog::McpSettingsDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("MCP Servers"));
    resize(720, 460);
    m_servers = McpServerConfig::loadAll();

    auto *lay = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("MCP servers give the chat more tools: databases, issue trackers, browsers, documentation… "
                                "Their tools appear next to the built-in ones; changes ask for permission like any other "
                                "(tools the server marks read-only run without asking)."), this);
    intro->setWordWrap(true);
    lay->addWidget(intro);

    auto *row = new QHBoxLayout;
    m_list = new QListWidget(this);
    row->addWidget(m_list, 1);
    auto *buttons = new QVBoxLayout;
    auto *add = new QPushButton(tr("Add…"), this);
    m_edit = new QPushButton(tr("Edit…"), this);
    m_remove = new QPushButton(tr("Remove"), this);
    m_restart = new QPushButton(tr("Restart"), this);
    auto *import = new QPushButton(tr("Import JSON…"), this);
    import->setToolTip(tr("claude_desktop_config.json, .mcp.json (Claude Code), mcp.json (Cursor)"));
    for (QPushButton *b : {add, m_edit, m_remove, m_restart, import})
        buttons->addWidget(b);
    buttons->addStretch(1);
    row->addLayout(buttons);
    lay->addLayout(row, 1);

    m_details = new QLabel(this);
    m_details->setWordWrap(true);
    m_details->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_details->setMinimumHeight(90);
    m_details->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    lay->addWidget(m_details);

    auto *box = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::accept);
    lay->addWidget(box);

    connect(add, &QPushButton::clicked, this, &McpSettingsDialog::addServer);
    connect(m_edit, &QPushButton::clicked, this, &McpSettingsDialog::editServer);
    connect(m_remove, &QPushButton::clicked, this, &McpSettingsDialog::removeServer);
    connect(import, &QPushButton::clicked, this, &McpSettingsDialog::importJson);
    connect(m_restart, &QPushButton::clicked, this, [this] {
        const int i = currentIndex();
        if (i >= 0)
            McpManager::instance()->restart(m_servers[i].id);
    });
    connect(m_list, &QListWidget::currentRowChanged, this, &McpSettingsDialog::showDetails);
    connect(m_list, &QListWidget::itemDoubleClicked, this, &McpSettingsDialog::editServer);
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
        if (m_updating)
            return;
        const int i = m_list->row(it);
        if (i >= 0 && i < m_servers.size() && m_servers[i].enabled != (it->checkState() == Qt::Checked)) {
            m_servers[i].enabled = it->checkState() == Qt::Checked;
            saveAndReload();
        }
    });
    connect(McpManager::instance(), &McpManager::changed, this, &McpSettingsDialog::refresh);
    refresh();
}

int McpSettingsDialog::currentIndex() const
{
    const int i = m_list->currentRow();
    return (i >= 0 && i < m_servers.size()) ? i : -1;
}

McpClient *McpSettingsDialog::clientFor(const QString &id) const
{
    for (McpClient *c : McpManager::instance()->clients())
        if (c->config().id == id)
            return c;
    return nullptr;
}

void McpSettingsDialog::refresh()
{
    m_updating = true;
    const int cur = m_list->currentRow();
    m_list->clear();
    for (const McpServerConfig &s : std::as_const(m_servers)) {
        QString status;
        McpClient *c = clientFor(s.id);
        if (!s.enabled)
            status = tr("off");
        else if (!c)
            status = tr("not started");
        else if (c->state() == McpClient::Ready)
            status = tr("\u25CF connected, %n tool(s)", nullptr, int(c->tools().size()));
        else if (c->state() == McpClient::Starting)
            status = tr("connecting…");
        else if (c->state() == McpClient::Failed)
            status = tr("\u26A0 error");
        else
            status = tr("stopped");
        auto *it = new QListWidgetItem(QStringLiteral("%1  \u2014  %2").arg(s.name, status), m_list);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(s.enabled ? Qt::Checked : Qt::Unchecked);
        it->setToolTip(tr("Checkbox: server on/off"));
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(qBound(0, cur, m_list->count() - 1));
    m_updating = false;
    showDetails();
}

void McpSettingsDialog::showDetails()
{
    const int i = currentIndex();
    m_edit->setEnabled(i >= 0);
    m_remove->setEnabled(i >= 0);
    m_restart->setEnabled(i >= 0 && m_servers[i].enabled);
    if (i < 0) {
        m_details->setText(m_servers.isEmpty() ? tr("No servers yet. Add one, or import the list from Claude Desktop, "
                                                    "Claude Code (.mcp.json) or Cursor.")
                                               : QString());
        return;
    }
    const McpServerConfig &s = m_servers[i];
    QString html = s.transport == QLatin1String("http")
        ? QStringLiteral("<b>HTTP</b> %1").arg(s.url.toHtmlEscaped())
        : QStringLiteral("<b>%1</b> <code>%2</code>").arg(tr("Command:"), joinCommand(s.command, s.args).toHtmlEscaped());
    if (McpClient *c = clientFor(s.id)) {
        if (!c->serverInfo().isEmpty())
            html += QStringLiteral("<br>%1 %2").arg(tr("Server:"), c->serverInfo().toHtmlEscaped());
        if (c->state() == McpClient::Ready) {
            QStringList names;
            for (const McpTool &t : c->tools())
                names << t.name;
            html += QStringLiteral("<br>%1 %2").arg(tr("Tools:"), names.join(QStringLiteral(", ")).toHtmlEscaped());
        }
        if (!c->error().isEmpty())
            html += QStringLiteral("<br><span style=\"color:#d13438\">%1</span>").arg(c->error().toHtmlEscaped());
        if (c->state() == McpClient::Failed && !c->stderrTail().isEmpty())
            html += QStringLiteral("<pre>%1</pre>").arg(c->stderrTail().right(1500).toHtmlEscaped());
    }
    m_details->setText(html);
}

void McpSettingsDialog::saveAndReload()
{
    McpServerConfig::saveAll(m_servers);
    m_servers = McpServerConfig::loadAll();
    McpManager::instance()->reload();
    refresh();
}

void McpSettingsDialog::addServer()
{
    McpServerDialog dlg(McpServerConfig(), this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_servers << dlg.config();
    saveAndReload();
    m_list->setCurrentRow(m_list->count() - 1);
}

void McpSettingsDialog::editServer()
{
    const int i = currentIndex();
    if (i < 0)
        return;
    McpServerDialog dlg(m_servers[i], this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_servers[i] = dlg.config();
    saveAndReload();
}

void McpSettingsDialog::removeServer()
{
    const int i = currentIndex();
    if (i < 0)
        return;
    if (QMessageBox::question(this, tr("Remove MCP server"), tr("Remove \u201c%1\u201d?").arg(m_servers[i].name)) != QMessageBox::Yes)
        return;
    m_servers.removeAt(i);
    saveAndReload();
}

void McpSettingsDialog::importJson()
{
    const QString start = QFileInfo::exists(claudeDesktopConfigPath()) ? claudeDesktopConfigPath() : QDir::homePath();
    const QString path = QFileDialog::getOpenFileName(this, tr("Import MCP servers"), start, tr("JSON (*.json);;All files (*)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Import MCP servers"), f.errorString());
        return;
    }
    QString err;
    const QVector<McpServerConfig> found = McpServerConfig::fromClaudeJson(QJsonDocument::fromJson(f.readAll()).object(), &err);
    if (found.isEmpty()) {
        QMessageBox::warning(this, tr("Import MCP servers"), err.isEmpty() ? tr("No servers found.") : err);
        return;
    }
    int added = 0;
    for (const McpServerConfig &c : found) {
        bool exists = false;
        for (const McpServerConfig &s : std::as_const(m_servers))
            exists = exists || s.name == c.name;
        if (!exists) {
            m_servers << c;
            ++added;
        }
    }
    saveAndReload();
    QMessageBox::information(this, tr("Import MCP servers"),
                             tr("Added: %1. Skipped (already in the list): %2.").arg(added).arg(found.size() - added));
}

// ================================================================ McpServerDialog

McpServerDialog::McpServerDialog(const McpServerConfig &cfg, QWidget *parent) : QDialog(parent), m_cfg(cfg)
{
    setWindowTitle(cfg.name.isEmpty() ? tr("Add MCP Server") : tr("MCP Server \u2014 %1").arg(cfg.name));
    setMinimumWidth(560);
    auto *lay = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    m_name = new QLineEdit(cfg.name, this);
    m_name->setPlaceholderText(QStringLiteral("github"));
    form->addRow(tr("Name:"), m_name);
    m_transport = new QComboBox(this);
    m_transport->addItem(tr("Program on this computer (stdio)"), QStringLiteral("stdio"));
    m_transport->addItem(tr("Remote server (HTTP)"), QStringLiteral("http"));
    m_transport->setCurrentIndex(cfg.transport == QLatin1String("http") ? 1 : 0);
    form->addRow(tr("Type:"), m_transport);
    lay->addLayout(form);

    m_pages = new QStackedWidget(this);
    auto *stdioPage = new QWidget(m_pages);
    auto *sf = new QFormLayout(stdioPage);
    sf->setContentsMargins(0, 0, 0, 0);
    m_command = new QLineEdit(cfg.command.isEmpty() ? QString() : joinCommand(cfg.command, cfg.args), stdioPage);
    m_command->setPlaceholderText(QStringLiteral("npx -y @modelcontextprotocol/server-filesystem C:\\Projects"));
    sf->addRow(tr("Command:"), m_command);
    m_cwd = new QLineEdit(cfg.cwd, stdioPage);
    m_cwd->setPlaceholderText(tr("optional"));
    sf->addRow(tr("Working folder:"), m_cwd);
    m_env = new QPlainTextEdit(cfg.env.join(QLatin1Char('\n')), stdioPage);
    m_env->setPlaceholderText(QStringLiteral("GITHUB_TOKEN=ghp_…"));
    m_env->setMaximumHeight(90);
    sf->addRow(tr("Environment\n(KEY=VALUE per line):"), m_env);
    m_pages->addWidget(stdioPage);

    auto *httpPage = new QWidget(m_pages);
    auto *hf = new QFormLayout(httpPage);
    hf->setContentsMargins(0, 0, 0, 0);
    m_url = new QLineEdit(cfg.url, httpPage);
    m_url->setPlaceholderText(QStringLiteral("https://example.com/mcp"));
    hf->addRow(tr("Address:"), m_url);
    m_token = new QLineEdit(cfg.token, httpPage);
    m_token->setEchoMode(QLineEdit::Password);
    m_token->setPlaceholderText(tr("optional, sent as \u201cAuthorization: Bearer \u2026\u201d"));
    hf->addRow(tr("Token:"), m_token);
    m_pages->addWidget(httpPage);
    m_pages->setCurrentIndex(m_transport->currentIndex());
    lay->addWidget(m_pages);
    connect(m_transport, &QComboBox::currentIndexChanged, m_pages, &QStackedWidget::setCurrentIndex);

    auto *note = new QLabel(SecretStore::isAvailable()
                                ? tr("Environment variables and the token are stored in %1.").arg(SecretStore::backendName())
                                : tr("Environment variables and the token are stored in the settings file."), this);
    note->setEnabled(false);
    note->setWordWrap(true);
    lay->addWidget(note);

    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
        if (m_name->text().trimmed().isEmpty()) {
            QMessageBox::warning(this, windowTitle(), tr("Enter a name."));
            return;
        }
        const bool http = m_transport->currentData().toString() == QLatin1String("http");
        if (http ? m_url->text().trimmed().isEmpty() : m_command->text().trimmed().isEmpty()) {
            QMessageBox::warning(this, windowTitle(), http ? tr("Enter the server address.") : tr("Enter the command."));
            return;
        }
        accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(box);
}

McpServerConfig McpServerDialog::config() const
{
    McpServerConfig c = m_cfg; // id и enabled сохраняются
    c.name = m_name->text().trimmed();
    c.transport = m_transport->currentData().toString();
    if (c.transport == QLatin1String("http")) {
        c.url = m_url->text().trimmed();
        c.token = m_token->text().trimmed();
        c.command.clear();
        c.args.clear();
        c.env.clear();
    } else {
        QStringList parts = QProcess::splitCommand(m_command->text().trimmed());
        c.command = parts.isEmpty() ? QString() : parts.takeFirst();
        c.args = parts;
        c.cwd = m_cwd->text().trimmed();
        c.env.clear();
        for (const QString &l : m_env->toPlainText().split(QLatin1Char('\n'), Qt::SkipEmptyParts))
            if (l.contains(QLatin1Char('=')))
                c.env << l.trimmed();
        c.url.clear();
        c.token.clear();
    }
    return c;
}
