#pragma once

#include "connectionprofile.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <atomic>
#include <memory>

class FileBackend;

// Подключение по профилю в фоновом потоке: окно не замирает, пока идёт
// DNS, TCP, рукопожатие SSH и вход. Этапы приходят сигналом stage(), итог —
// finished(). Готовый бэкенд переводится в поток окна и отдаётся получателю.
//
// cancel() не ждёт потока: результат просто выбрасывается, а бэкенд, если
// всё же подключится, удаляется. Сокет SSH ждёт не дольше 15 с и проверяет
// отмену каждые 200 мс, так что поток заканчивается быстро.
class ConnectTask : public QObject
{
    Q_OBJECT
public:
    explicit ConnectTask(const ConnectionProfile &profile, QObject *parent = nullptr);
    ~ConnectTask() override; // отменяет, если ещё идёт

    void start();
    void cancel();
    bool isRunning() const { return m_running; }
    QString currentStage() const { return m_stage; }
    qint64 elapsedMs() const { return m_timer.isValid() ? m_timer.elapsed() : 0; }
    const ConnectionProfile &profile() const { return m_profile; }

signals:
    void stage(const QString &text);
    // backend — во владение получателю (nullptr при ошибке); после отмены не приходит
    void finished(FileBackend *backend, const QString &error);

private:
    ConnectionProfile m_profile;
    std::shared_ptr<std::atomic_bool> m_cancel;
    bool m_running = false;
    QString m_stage;
    QElapsedTimer m_timer;
};
