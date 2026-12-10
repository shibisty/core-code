#include "shellsession.h"
#include "backendregistry.h"
#include "sshmanager.h"

#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <atomic>

namespace {

QString shQuote(const QString &s)
{
    QString r = s;
    r.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + r + QLatin1Char('\'');
}

// ---- SSH: свой поток, своё соединение, shell-канал с PTY ------------------
class SshShellSession : public ShellSession
{
public:
    SshShellSession(const ConnectionProfile &profile, QObject *parent)
        : ShellSession(parent), m_profile(profile) {}
    ~SshShellSession() override { close(); }

    bool start(const QString &workDir, int cols, int rows) override
    {
        if (m_thread)
            return true;
        m_stop = false;
        m_cols = cols;
        m_rows = rows;
        m_thread = QThread::create([this, workDir] { run(workDir); });
        m_thread->start();
        return true;
    }

    void write(const QByteArray &data) override
    {
        QMutexLocker l(&m_mutex);
        m_input += data;
    }

    void resize(int cols, int rows) override
    {
        QMutexLocker l(&m_mutex);
        m_cols = cols;
        m_rows = rows;
        m_resizePending = true;
    }

    void close() override
    {
        if (!m_thread)
            return;
        m_stop = true;
        m_thread->wait(5000);
        delete m_thread;
        m_thread = nullptr;
    }

    QString errorString() const override { return m_error; }

private:
    void run(const QString &workDir)
    {
        QString err;
        FileBackend *fb = BackendRegistry::instance().createAndConnect(m_profile, &err);
        auto *ssh = dynamic_cast<SshManager *>(fb);
        if (!ssh) {
            delete fb;
            m_error = err.isEmpty() ? QStringLiteral("Not an SSH connection") : err;
            emit finished(m_error);
            return;
        }
        int cols, rows;
        {
            QMutexLocker l(&m_mutex);
            cols = m_cols;
            rows = m_rows;
            m_resizePending = false;
        }
        if (!ssh->shellOpen(cols, rows)) {
            m_error = ssh->lastError();
            delete ssh;
            emit finished(m_error);
            return;
        }
        if (!workDir.isEmpty())
            ssh->shellWrite(QStringLiteral("cd %1 && clear\n").arg(shQuote(workDir)).toUtf8());

        QString reason = QStringLiteral("Session closed");
        while (!m_stop) {
            QByteArray in;
            bool doResize = false;
            {
                QMutexLocker l(&m_mutex);
                in.swap(m_input);
                doResize = m_resizePending;
                m_resizePending = false;
                cols = m_cols;
                rows = m_rows;
            }
            if (doResize)
                ssh->shellResize(cols, rows);
            if (!in.isEmpty() && !ssh->shellWrite(in)) {
                reason = QStringLiteral("Write failed");
                break;
            }
            QByteArray out;
            const int r = ssh->shellPoll(out, 30);
            if (!out.isEmpty())
                emit dataReceived(out);
            if (r < 0)
                break;
        }
        delete ssh; // закрывает канал и соединение
        emit finished(reason);
    }

    ConnectionProfile m_profile;
    QThread *m_thread = nullptr;
    std::atomic<bool> m_stop{false};
    QMutex m_mutex;
    QByteArray m_input;
    int m_cols = 100, m_rows = 30;
    bool m_resizePending = false;
    QString m_error;
};

} // namespace

ShellSession *createShellSession(const ConnectionProfile &profile, QObject *parent, QString *error)
{
    if (profile.type == QLatin1String("ssh"))
        return new SshShellSession(profile, parent);
    if (error)
        *error = QObject::tr("SSH terminal is available only for SSH connections.");
    return nullptr;
}
