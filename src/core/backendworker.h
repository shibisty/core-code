#pragma once

#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QThread>
#include <atomic>
#include <functional>
#include <type_traits>
#include "commandexecutor.h"
#include "connectionprofile.h"
#include "filebackend.h"

// Собственное подключение + собственный поток для одного инструмента
// (терминал, git, чат...). Сессии libssh2 не потокобезопасны и блокируют,
// поэтому инструмент не делит подключение с деревом файлов, а получает по
// профилю своё, и все его операции идут в рабочем потоке; результат
// возвращается в поток контекста (обычно — UI) через очередь событий.
//
//   worker->run([=](FileBackend *b) { ... тяжёлая работа ... return value; },
//               this, [=](const T &value) { ... в потоке UI ... });
//
// Задания выполняются строго по очереди. Джоб получает nullptr, если
// подключиться не удалось. Если context к моменту готовности результата
// уже удалён — результат тихо отбрасывается.
class BackendWorker : public QObject
{
    Q_OBJECT
public:
    explicit BackendWorker(const ConnectionProfile &profile, QObject *parent = nullptr);
    ~BackendWorker() override; // дожидается окончания текущего задания

    // Запускает поток и подключение (асинхронно). Можно вызывать run() сразу
    // после start(): задания встанут в очередь за подключением.
    void start();

    bool isReady() const { return m_ready; }              // подключено
    bool canExec() const { return m_canExec; }            // умеет запускать команды
    QString lastError() const;                            // ошибка подключения

    struct CommandOutcome {
        bool started = false; // false — не запустилось/таймаут, см. error
        QString error;
        ExecResult result;
    };
    using CommandDone = std::function<void(const CommandOutcome &)>;

    void runCommand(const QString &workDir, const QString &program, const QStringList &args,
                    QObject *context, CommandDone done);

    template <class Job, class Done>
    void run(Job job, QObject *context, Done done)
    {
        using R = std::invoke_result_t<Job, FileBackend *>;
        QPointer<QObject> ctx(context);
        post([this, job = std::move(job), done = std::move(done), ctx]() mutable {
            ensureBackend(); // соединение оборвалось — тихо переподключаемся перед заданием
            if constexpr (std::is_void_v<R>) {
                job(m_backend);
                if (ctx)
                    QMetaObject::invokeMethod(ctx.data(), [done = std::move(done)]() mutable { done(); },
                                              Qt::QueuedConnection);
            } else {
                R r = job(m_backend);
                if (ctx)
                    QMetaObject::invokeMethod(ctx.data(),
                                              [done = std::move(done), r = std::move(r)]() mutable { done(r); },
                                              Qt::QueuedConnection);
            }
        });
    }

signals:
    void connectionChanged(bool ok, const QString &error); // поток UI

private:
    void post(std::function<void()> fn);
    void ensureBackend(); // в рабочем потоке

    ConnectionProfile m_profile;
    QThread m_thread;
    QObject *m_ctx = nullptr;        // живёт в m_thread
    FileBackend *m_backend = nullptr; // трогать только из m_thread
    std::atomic<bool> m_ready{false};
    std::atomic<bool> m_canExec{false};
    bool m_started = false;
    mutable QMutex m_errMutex;
    QString m_error;
};
