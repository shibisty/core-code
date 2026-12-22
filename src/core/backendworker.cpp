#include "backendworker.h"
#include "backendregistry.h"
#include <QMutexLocker>

BackendWorker::BackendWorker(const ConnectionProfile &profile, QObject *parent)
    : QObject(parent), m_profile(profile)
{
    m_ctx = new QObject; // без родителя — чтобы можно было переселить
    m_ctx->moveToThread(&m_thread);
}

BackendWorker::~BackendWorker()
{
    if (m_thread.isRunning()) {
        // Закрываем соединение в его собственном потоке (после текущего задания).
        QMetaObject::invokeMethod(m_ctx, [this] {
            if (m_backend) {
                m_backend->disconnectBackend();
                delete m_backend;
                m_backend = nullptr;
            }
        }, Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
    }
    delete m_ctx;
}

QString BackendWorker::lastError() const
{
    QMutexLocker l(&m_errMutex);
    return m_error;
}

void BackendWorker::post(std::function<void()> fn)
{
    QMetaObject::invokeMethod(m_ctx, [fn = std::move(fn)]() mutable { fn(); }, Qt::QueuedConnection);
}

void BackendWorker::start()
{
    if (m_started)
        return;
    m_started = true;
    m_thread.start();

    const ConnectionProfile profile = m_profile;
    QPointer<BackendWorker> self(this);
    post([this, profile, self] {
        QString err;
        m_backend = BackendRegistry::instance().createAndConnect(profile, &err);
        const bool ok = m_backend != nullptr;
        m_ready = ok;
        m_canExec = ok && executorOf(m_backend) != nullptr;
        {
            QMutexLocker l(&m_errMutex);
            m_error = ok ? QString() : err;
        }
        if (self)
            QMetaObject::invokeMethod(self.data(), [self, ok, err] {
                if (self)
                    emit self->connectionChanged(ok, err);
            }, Qt::QueuedConnection);
    });
}

void BackendWorker::runCommand(const QString &workDir, const QString &program, const QStringList &args,
                               QObject *context, CommandDone done)
{
    run([workDir, program, args, this](FileBackend *b) {
        CommandOutcome o;
        if (!b) {
            o.error = lastError().isEmpty() ? QStringLiteral("Not connected") : lastError();
            return o;
        }
        CommandExecutor *ex = executorOf(b);
        if (!ex) {
            o.error = QStringLiteral("Running commands is not supported by this connection type");
            return o;
        }
        o.started = ex->exec(workDir, program, args, o.result);
        if (!o.started)
            o.error = ex->execError();
        return o;
    }, context, [done = std::move(done)](const CommandOutcome &o) { done(o); });
}

void BackendWorker::ensureBackend()
{
    if (m_backend && m_backend->isConnected())
        return;
    if (m_backend) {
        delete m_backend;
        m_backend = nullptr;
    }
    QString err;
    m_backend = BackendRegistry::instance().createAndConnect(m_profile, &err);
    m_ready = m_backend != nullptr;
    m_canExec = m_backend && executorOf(m_backend) != nullptr;
    QMutexLocker l(&m_errMutex);
    m_error = m_backend ? QString() : err;
}
