#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include "connectionprofile.h"

// Размер и время изменения файла на сервере — чтобы заметить чужие правки
struct RemoteStat {
    bool ok = false;
    bool notFound = false;  // файла больше нет (удалён или переименован)
    qint64 size = -1;
    qint64 mtimeMs = 0;     // мс с 1970 (SFTP и FTP — с точностью до секунды)
    bool sameAs(const RemoteStat &o) const { return ok == o.ok && size == o.size && mtimeMs == o.mtimeMs; }
};

// Единая запись о файле/папке — одинаковая для всех типов подключения.
struct FileEntry {
    QString name;
    bool isDir = false;
    qint64 size = 0;
};

// Общий интерфейс для всех типов подключения: локальная папка, SSH/SFTP,
// FTP — и в будущем AWS S3, Git и т.д. MainWindow и остальной UI работают
// только через этот интерфейс и не знают, с чем именно говорят.
//
// Чтобы добавить новый тип подключения:
//   1. Реализуйте класс, наследующий FileBackend (см. backends/localbackend.h
//      как самый простой пример).
//   2. Реализуйте connectUsingProfile() — как ваш бэкенд трактует поля
//      ConnectionProfile (host/port/user/password/keyPath/remoteDir) зависит
//      от вас; поля общие для всех типов, а не жёсткая схема на каждый тип.
//   3. Зарегистрируйте класс в BackendRegistry (core/backendregistry.h) —
//      одна строка в registerBuiltinBackends() (main.cpp) — и тип сразу
//      появится в списке при создании нового подключения.
class FileBackend
{
public:
    using ProgressCallback = std::function<void(qint64 bytesDone)>;
    using CancelCallback = std::function<bool()>;

    virtual ~FileBackend() = default;

    // --- Подключение в фоновом потоке (ConnectTask) ---
    // Этапы ("Connecting to host…", "Authenticating…") — для строки состояния;
    // колбэк вызывается из потока подключения.
    using StageCallback = std::function<void(const QString &stage)>;
    void setStageCallback(StageCallback cb) { m_stage = std::move(cb); }
    // Флаг отмены: бэкенд проверяет его между этапами и в ожидании сокета
    void setCancelFlag(std::shared_ptr<std::atomic_bool> flag) { m_cancelFlag = std::move(flag); }
    // Подключение шло в другом потоке: перевести свои Qt-объекты (сокеты) в поток окна.
    // Вызывается из потока, где бэкенд создан.
    virtual void moveToThreadHook(class QThread *) {}
    // Прервать идущую операцию из другого потока (Cancel): закрыть сокет, чтобы
    // блокирующий вызов вернулся с ошибкой. Соединение после этого потеряно.
    virtual void abortOperation() {}

    // Подключается, используя поля профиля так, как это нужно конкретному
    // типу бэкенда (SSH использует host/port/user/password/keyPath, Local —
    // только remoteDir как путь на диске, и т.д.)
    virtual bool connectUsingProfile(const ConnectionProfile &profile) = 0;

    virtual bool isConnected() const = 0;

    // Поддержание соединения (вызывается раз в ~30 с, пока окно простаивает):
    // не даёт роутерам/файрволам закрыть «тихое» соединение и замечает обрыв.
    // false — соединение потеряно (после этого isConnected() тоже false).
    virtual bool keepAlive() { return isConnected(); }
    virtual void disconnectBackend() = 0;

    virtual bool listDir(const QString &path, QVector<FileEntry> &out) = 0;

    virtual bool downloadFile(const QString &remotePath, const QString &localPath,
                               const ProgressCallback &onProgress = nullptr,
                               const CancelCallback &onCancelRequested = nullptr) = 0;
    virtual bool uploadFile(const QString &localPath, const QString &remotePath,
                             const ProgressCallback &onProgress = nullptr,
                             const CancelCallback &onCancelRequested = nullptr) = 0;

    virtual bool createEmptyFile(const QString &path) = 0;
    virtual bool removeFile(const QString &path) = 0;
    virtual bool createDir(const QString &path) = 0;
    virtual bool removeDirRecursive(const QString &path) = 0;
    // Переименовать или переместить файл/папку в пределах подключения
    virtual bool rename(const QString &from, const QString &to)
    {
        Q_UNUSED(from); Q_UNUSED(to);
        m_lastError = QStringLiteral("Renaming is not supported by this connection type");
        return false;
    }

    // Размер и время изменения файла (без чтения содержимого)
    virtual RemoteStat stat(const QString &path)
    {
        Q_UNUSED(path);
        m_lastError = QStringLiteral("Not supported by this connection type");
        return RemoteStat();
    }

    // Для локального бэкенда "путь на сервере" — это и есть реальный путь на
    // диске: тогда download/upload можно пропустить и редактировать файл
    // прямо на месте, без временной копии. Остальные бэкенды возвращают false.
    virtual bool isDirectAccess() const { return false; }

    QString lastError() const { return m_lastError; }

protected:
    QString m_lastError;

    void reportStage(const QString &stage) const
    {
        if (m_stage)
            m_stage(stage);
    }
    bool connectCancelled() const { return m_cancelFlag && m_cancelFlag->load(); }

private:
    StageCallback m_stage;
    std::shared_ptr<std::atomic_bool> m_cancelFlag;
};
