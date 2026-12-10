#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include "connectionprofile.h"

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

    // Подключается, используя поля профиля так, как это нужно конкретному
    // типу бэкенда (SSH использует host/port/user/password/keyPath, Local —
    // только remoteDir как путь на диске, и т.д.)
    virtual bool connectUsingProfile(const ConnectionProfile &profile) = 0;

    virtual bool isConnected() const = 0;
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

    // Для локального бэкенда "путь на сервере" — это и есть реальный путь на
    // диске: тогда download/upload можно пропустить и редактировать файл
    // прямо на месте, без временной копии. Остальные бэкенды возвращают false.
    virtual bool isDirectAccess() const { return false; }

    QString lastError() const { return m_lastError; }

protected:
    QString m_lastError;
};
