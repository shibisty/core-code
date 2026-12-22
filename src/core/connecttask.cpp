#include "connecttask.h"

#include "backendregistry.h"
#include "filebackend.h"

#include <QCoreApplication>
#include <QPointer>
#include <QThread>

ConnectTask::ConnectTask(const ConnectionProfile &profile, QObject *parent)
    : QObject(parent), m_profile(profile)
{
}

ConnectTask::~ConnectTask()
{
    cancel();
}

void ConnectTask::start()
{
    if (m_running)
        return;
    m_running = true;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_timer.start();
    m_stage = tr("Starting\u2026");

    QPointer<ConnectTask> self(this);
    const ConnectionProfile profile = m_profile;
    auto cancelFlag = m_cancel;
    QThread *mainThread = thread();

    QThread *th = QThread::create([self, profile, cancelFlag, mainThread] {
        auto post = [](std::function<void()> fn) {
            QMetaObject::invokeMethod(qApp, std::move(fn), Qt::QueuedConnection);
        };
        QString err;
        FileBackend *b = BackendRegistry::instance().createAndConnect(
            profile, &err,
            [self, cancelFlag, post](const QString &text) {
                if (cancelFlag->load())
                    return;
                post([self, text] {
                    if (self && self->m_running) {
                        self->m_stage = text;
                        emit self->stage(text);
                    }
                });
            },
            cancelFlag);
        if (b)
            b->moveToThreadHook(mainThread); // сокеты должны жить в потоке окна
        post([self, b, err, cancelFlag] {
            if (!self || cancelFlag->load()) {
                delete b; // отменено — соединение не нужно
                return;
            }
            self->m_running = false;
            emit self->finished(b, b ? QString() : err);
        });
    });
    connect(th, &QThread::finished, th, &QObject::deleteLater);
    th->start();
}

void ConnectTask::cancel()
{
    if (m_cancel)
        m_cancel->store(true);
    m_running = false;
}
