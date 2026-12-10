#include "commandview.h"
#include "toolregistry.h"
#include "backendworker.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

CommandView::CommandView(ToolHost *host, QWidget *parent) : ToolView(parent), m_host(host)
{
    m_input = new QLineEdit(this);
    m_runButton = new QPushButton(this);
    m_output = new QPlainTextEdit(this);
    m_output->setReadOnly(true);
    m_output->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_output->setLineWrapMode(QPlainTextEdit::NoWrap);

    auto *row = new QHBoxLayout;
    row->addWidget(m_input, 1);
    row->addWidget(m_runButton);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addLayout(row);
    lay->addWidget(m_output, 1);

    connect(m_input, &QLineEdit::returnPressed, this, &CommandView::run);
    connect(m_runButton, &QPushButton::clicked, this, &CommandView::run);
    retranslate();
}

QString CommandView::toolTitle() const
{
    return QCoreApplication::translate("Tools", "Run Command");
}

void CommandView::retranslate()
{
    m_input->setPlaceholderText(tr("Command to run in the current folder, e.g. git status"));
    m_runButton->setText(tr("Run"));
}

void CommandView::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslate();
    ToolView::changeEvent(e);
}

void CommandView::applyTheme(const Theme &) {} // цвета берутся из общего QSS

void CommandView::run()
{
    const QString text = m_input->text().trimmed();
    if (text.isEmpty() || m_running)
        return;

    BackendWorker *w = m_host->toolConnection();
    if (!w) {
        m_output->appendPlainText(tr("Not connected."));
        return;
    }

    QString program = QStringLiteral("sh");
    QStringList args{QStringLiteral("-c"), text};
#ifdef Q_OS_WIN
    if (m_host->currentProfile().type == QLatin1String("local") || m_host->currentProfile().type.isEmpty()) {
        program = QStringLiteral("cmd");
        args = {QStringLiteral("/c"), text};
    }
#endif

    m_running = true;
    m_runButton->setEnabled(false);
    m_output->appendPlainText(QStringLiteral("$ ") + text);

    w->runCommand(m_host->currentDirectory(), program, args, this,
                  [this](const BackendWorker::CommandOutcome &o) {
        m_running = false;
        m_runButton->setEnabled(true);
        if (!o.started) {
            m_output->appendPlainText(tr("Error: %1").arg(o.error));
            return;
        }
        const QString out = QString::fromUtf8(o.result.out);
        const QString err = QString::fromUtf8(o.result.err);
        if (!out.isEmpty())
            m_output->appendPlainText(out.endsWith(QLatin1Char('\n')) ? out.chopped(1) : out);
        if (!err.isEmpty())
            m_output->appendPlainText(err.endsWith(QLatin1Char('\n')) ? err.chopped(1) : err);
        if (o.result.truncated)
            m_output->appendPlainText(tr("[output truncated]"));
        m_output->appendPlainText(tr("[exit code %1]").arg(o.result.exitCode));
    });
}
