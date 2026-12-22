#pragma once

#include "filebackend.h"

#include <QPointer>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>

class QThread;
class QObject;
class QWidget;

// Основное подключение окна (дерево, открытие и сохранение вкладок) — через
// этот посредник. Каждый вызов выполняется в отдельном потоке ввода-вывода,
// а вызывающий код в потоке окна ждёт результат, продолжая обрабатывать
// события: окно перерисовывается, индикатор крутится, «Не отвечает» не бывает.
//
// Пока вызов короткий (< 0,6 с), ввод пользователя откладывается (клавиши и
// щелчки дойдут после) — так нельзя случайно начать вторую операцию посреди
// первой. Если дольше — появляется маленькое окно «Reading folder… [Cancel]»
// (модальное, поэтому остальное окно ввод не получает). Cancel прерывает
// операцию: передачу файла — между кусками, остальное — закрытием сокета
// (соединение потом переподключается в фоне).
//
// Вызовы выполняются строго по очереди в одном потоке, так что сам бэкенд
// по-прежнему однопоточный.
class BackendProxy : public FileBackend
{
public:
    explicit BackendProxy(FileBackend *real); // владеет real; real должен жить в текущем потоке
    ~BackendProxy() override;                 // не ждёт: закрытие соединения доделывает поток

    FileBackend *real() const { return m_real; }
    bool busy() const { return m_depth > 0; }
    bool lastCallCancelled() const { return m_lastCancelled; } // пользователь нажал Cancel

    static void setDialogParent(QWidget *w);

    bool connectUsingProfile(const ConnectionProfile &) override { return false; } // подключает ConnectTask
    bool isConnected() const override;
    bool keepAlive() override;
    void disconnectBackend() override;
    bool listDir(const QString &path, QVector<FileEntry> &out) override;
    bool downloadFile(const QString &remotePath, const QString &localPath,
                      const ProgressCallback &progress = nullptr, const CancelCallback &cancel = nullptr) override;
    bool uploadFile(const QString &localPath, const QString &remotePath,
                    const ProgressCallback &progress = nullptr, const CancelCallback &cancel = nullptr) override;
    bool createEmptyFile(const QString &path) override;
    bool removeFile(const QString &path) override;
    bool createDir(const QString &path) override;
    bool removeDirRecursive(const QString &path) override;
    bool rename(const QString &from, const QString &to) override;
    bool isDirectAccess() const override;
    RemoteStat stat(const QString &path) override; // ждёт, но без окна ожидания

    // Без ожидания: результат придёт в done в потоке окна (фоновая проверка
    // открытых файлов не должна откладывать ввод пользователя)
    void statAsync(const QString &path, std::function<void(const RemoteStat &)> done);

private:
    // fn выполняется в потоке ввода-вывода; описание — для окна ожидания;
    // userCancel — отмена вызывающего кода (опрашивается в потоке окна)
    bool call(const QString &what, const std::function<bool()> &fn, bool quiet = false,
              const CancelCallback &userCancel = nullptr);

    FileBackend *m_real;
    QThread *m_thread;
    QObject *m_ctx;                      // живёт в m_thread: через него ставим вызовы в очередь
    std::shared_ptr<std::atomic_bool> m_cancel = std::make_shared<std::atomic_bool>(false);
    std::shared_ptr<std::atomic_bool> m_alive = std::make_shared<std::atomic_bool>(true);
    int m_depth = 0;                     // вложенные ожидания (вторая операция во время первой)
    bool m_lastCancelled = false;
    bool m_directAccess = false;

    static QPointer<QWidget> s_dialogParent;
};
