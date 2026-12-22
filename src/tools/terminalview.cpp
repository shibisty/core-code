#include "terminalview.h"
#include "terminalwidget.h"
#include "shellsession.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

static QString findPowerShell()
{
    const QString pwsh = QStandardPaths::findExecutable(QStringLiteral("pwsh"));
    if (!pwsh.isEmpty())
        return pwsh;
    const QString sys = qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows"))
                        + QStringLiteral("\\System32\\WindowsPowerShell\\v1.0\\powershell.exe");
    return QFileInfo::exists(sys) ? sys : QStringLiteral("powershell.exe");
}

TerminalView::TerminalView(ToolHost *host, Kind kind, bool elevated, QWidget *parent)
    : ToolView(parent), m_host(host), m_kind(kind), m_elevated(elevated)
{
    m_term = new TerminalWidget(this);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(m_term);
    setFocusProxy(m_term);

    connect(m_term, &TerminalWidget::finished, this, [this](int code) {
        note(tr("[Process exited with code %1]").arg(code));
    });

    if (m_kind == Ssh)
        startSsh();
    else
        startLocal();
}

TerminalView::~TerminalView()
{
    if (m_session) {
        m_session->disconnect(this);
        m_session->close();
        delete m_session;
        m_session = nullptr;
    }
}

void TerminalView::showEvent(QShowEvent *e)
{
    ToolView::showEvent(e);
    QTimer::singleShot(0, m_term, [t = m_term] { t->setFocus(Qt::OtherFocusReason); });
}

QString TerminalView::titleFor(Kind kind, bool elevated)
{
    QString n;
    switch (kind) {
    case Cmd: n = QStringLiteral("CMD"); break;
    case PowerShell: n = QStringLiteral("PowerShell"); break;
    case Shell: n = QFileInfo(qEnvironmentVariable("SHELL", QStringLiteral("sh"))).fileName(); break;
    case Ssh: n = QStringLiteral("SSH"); break;
    }
    return elevated ? n + QStringLiteral(" (admin)") : n;
}

QString TerminalView::toolTitle() const
{
    return titleFor(m_kind, m_elevated);
}

void TerminalView::note(const QString &text, int color)
{
    m_term->writeLocal(QStringLiteral("\r\n\x1b[%1m%2\x1b[0m\r\n").arg(color).arg(text).toUtf8());
}

void TerminalView::startLocal()
{
    QString program;
    QStringList args;
    if (m_kind == Cmd) {
        program = qEnvironmentVariable("ComSpec", QStringLiteral("cmd.exe"));
    } else if (m_kind == Shell) {
        program = qEnvironmentVariable("SHELL", QStringLiteral("/bin/bash"));
        args << QStringLiteral("-l"); // как в обычном терминале: с профилем пользователя
    } else {
        program = findPowerShell();
        args << QStringLiteral("-NoLogo");
    }

    // Папка: если открыто локальное подключение — его текущая папка, иначе домашняя
    QString dir = QDir::homePath();
    if (m_host->currentProfile().type == QLatin1String("local")) {
        const QString d = m_host->currentDirectory();
        if (!d.isEmpty() && QFileInfo(d).isDir())
            dir = d;
    }

    QString err;
    if (!m_term->start(program, args, dir, m_elevated, &err))
        note(err, 91);
}

void TerminalView::startSsh()
{
    const ConnectionProfile profile = m_host->currentProfile();
    if (profile.type != QLatin1String("ssh")) {
        note(tr("Open an SSH connection first."), 91);
        return;
    }
    QString err;
    m_session = createShellSession(profile, this, &err);
    if (!m_session) {
        note(err, 91);
        return;
    }
    connect(m_session, &ShellSession::finished, this, [this](const QString &reason) {
        note(reason == QLatin1String("Session closed") ? tr("[Session closed]") : QStringLiteral("[%1]").arg(reason));
    });
    connect(m_session, &ShellSession::connectionLost, this, [this] {
        note(tr("[Connection lost — reconnecting…]"), 33);
    });
    connect(m_session, &ShellSession::reconnectFailed, this, [this](const QString &error, int sec) {
        note(tr("[Cannot reconnect: %1. Next attempt in %2 s — press Enter to try now]").arg(error).arg(sec), 33);
    });
    connect(m_session, &ShellSession::reconnected, this, [this](const QString &dir) {
        note(dir.isEmpty() ? tr("[Reconnected]") : tr("[Reconnected — %1]").arg(dir), 32);
    });
    connect(m_term, &TerminalWidget::workDirChanged, m_session, &ShellSession::setWorkDir);
    m_term->attachSession(m_session);
    m_term->writeLocal(tr("Connecting…").toUtf8() + "\r\n");
    m_session->start(m_host->currentDirectory(), m_term->columns(), m_term->rows());
}

void TerminalView::connectionReset()
{
    if (m_kind != Ssh || !m_session)
        return; // локальные оболочки от подключения не зависят
    m_session->disconnect(this);
    m_session->close();
    note(tr("[Connection changed — session closed]"));
}

void TerminalView::connectionRestored()
{
    // У SSH-терминала своё соединение: он переподключается сам. Сеть вернулась —
    // не ждём его паузы между попытками.
    if (m_kind == Ssh && m_session)
        m_session->retryNow();
}

void TerminalView::applyZoom(double factor)
{
    m_term->setZoom(factor);
}
