#include "shellsession.h"
#include "backendregistry.h"
#include "sshmanager.h"

#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <QElapsedTimer>
#include <atomic>
#include <memory>

namespace {

// ---- SSH: свой поток, своё соединение, shell-канал с PTY ------------------
// При обрыве переподключается сама (паузы 2, 5, 10, 20, затем 30 с), пока вкладку
// не закроют; Enter во время ожидания — попытка сразу. Новая оболочка стартует в
// той папке, где была старая: её узнаём по PID через /proc (или lsof на macOS/BSD)
// после каждого Enter и раз в 15 с, либо из OSC 7, если оболочка его шлёт.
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
        {
            QMutexLocker l(&m_mutex);
            m_cols = cols;
            m_rows = rows;
            m_workDir = workDir;
        }
        m_thread = QThread::create([this] { run(); });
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
        m_cancel->store(true); // прерывает идущее подключение
        m_thread->wait(20000);
        delete m_thread;
        m_thread = nullptr;
    }

    QString errorString() const override { return m_error; }

    void setWorkDir(const QString &dir) override
    {
        if (dir.isEmpty())
            return;
        QMutexLocker l(&m_mutex);
        m_workDir = dir;
    }

    void retryNow() override { m_retryNow = true; }

private:
    enum class End { Stopped, Exited, Lost };

    QString workDir()
    {
        QMutexLocker l(&m_mutex);
        return m_workDir;
    }

    void run()
    {
        static const int kDelaysSec[] = {2, 5, 10, 20, 30};
        bool everConnected = false;
        int failures = 0;
        while (!m_stop) {
            QString err;
            FileBackend *fb = BackendRegistry::instance().createAndConnect(m_profile, &err, {}, m_cancel);
            auto *ssh = dynamic_cast<SshManager *>(fb);
            if (ssh) {
                int cols, rows;
                {
                    QMutexLocker l(&m_mutex);
                    cols = m_cols;
                    rows = m_rows;
                    m_resizePending = false;
                    m_input.clear(); // нажатое во время обрыва в новую оболочку не отправляем
                }
                const QString dir = workDir();
                if (ssh->shellOpen(cols, rows, dir)) {
                    if (everConnected)
                        emit reconnected(dir);
                    everConnected = true;
                    failures = 0;
                    const End end = loop(ssh);
                    delete ssh; // закрывает канал и соединение
                    if (end == End::Stopped)
                        return;
                    if (end == End::Exited) {
                        emit finished(QStringLiteral("Session closed"));
                        return;
                    }
                    emit connectionLost();
                    continue; // сразу первая попытка
                }
                err = ssh->lastError();
            }
            delete fb;
            if (!everConnected) { // первое подключение не удалось — как и раньше, без повторов
                m_error = err.isEmpty() ? QStringLiteral("Not an SSH connection") : err;
                emit finished(m_error);
                return;
            }
            const int delay = kDelaysSec[qMin(failures, 4)];
            ++failures;
            emit reconnectFailed(err, delay);
            waitBeforeRetry(delay * 1000);
        }
    }

    // Пауза перед следующей попыткой: прерывается закрытием, retryNow() или Enter
    void waitBeforeRetry(int ms)
    {
        m_retryNow = false;
        QElapsedTimer t;
        t.start();
        while (!m_stop && !m_retryNow && t.elapsed() < ms) {
            {
                QMutexLocker l(&m_mutex);
                const bool enter = m_input.contains('\r');
                m_input.clear();
                if (enter)
                    break;
            }
            QThread::msleep(100);
        }
    }

    End loop(SshManager *ssh)
    {
        static const QByteArray kPidMarker = QByteArrayLiteral("\x1b]7770;");
        QByteArray head;      // начало вывода, пока не нашли PID
        bool pidKnown = false;
        QString pid;
        QElapsedTimer sinceQuery;
        sinceQuery.start();
        qint64 queryAt = -1;  // когда спросить папку (после Enter)
        while (!m_stop) {
            QByteArray in;
            bool doResize = false;
            int cols, rows;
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
            if (!in.isEmpty()) {
                if (!ssh->shellWrite(in))
                    return End::Lost;
                if (in.contains('\r'))
                    queryAt = sinceQuery.elapsed() + 800; // после cd оболочке нужно мгновение
            }
            QByteArray out;
            const int r = ssh->shellPoll(out, 30);
            if (!out.isEmpty()) {
                if (!pidKnown) {
                    head += out;
                    const int at = head.indexOf(kPidMarker);
                    const int end = at < 0 ? -1 : head.indexOf('\x07', at);
                    if (end > 0) {
                        pid = QString::fromLatin1(head.mid(at + kPidMarker.size(), end - at - kPidMarker.size()));
                        pidKnown = !pid.isEmpty();
                        head.clear();
                    } else if (head.size() > 4096) {
                        pidKnown = true; // маркер не пришёл (странная оболочка) — работаем без него
                        head.clear();
                    }
                }
                emit dataReceived(out); // OSC 7770 терминал не показывает
            }
            if (r == -1)
                return End::Exited;
            if (r == -2 || !ssh->shellAlive(45000))
                return End::Lost;
            const qint64 now = sinceQuery.elapsed();
            if (!pid.isEmpty() && ((queryAt >= 0 && now >= queryAt) || now >= 15000)) {
                queryAt = -1;
                sinceQuery.restart();
                const QString q = QStringLiteral(
                    "readlink /proc/%1/cwd 2>/dev/null || lsof -a -p %1 -d cwd -Fn 2>/dev/null | sed -n 's/^n//p'")
                                      .arg(pid);
                const QString dir = ssh->shellQuery(q, 4000);
                if (dir.startsWith(QLatin1Char('/')) && !dir.contains(QLatin1Char('\n')))
                    setWorkDir(dir);
            }
        }
        return End::Stopped;
    }

    ConnectionProfile m_profile;
    QThread *m_thread = nullptr;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_retryNow{false};
    std::shared_ptr<std::atomic_bool> m_cancel = std::make_shared<std::atomic_bool>(false);
    QMutex m_mutex;
    QByteArray m_input;
    QString m_workDir;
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
