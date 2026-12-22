#pragma once

#include "filebackend.h"
#include "commandexecutor.h"

// Работа с локальной папкой на диске через тот же интерфейс, что и SSH/FTP.
// "Подключение" здесь — просто проверка, что папка существует.
class LocalBackend : public FileBackend, public CommandExecutor
{
public:
    RemoteStat stat(const QString &path) override;
    bool connectUsingProfile(const ConnectionProfile &profile) override
    {
        return connectToPath(profile.remoteDir);
    }
    bool connectToPath(const QString &rootPath);

    bool isConnected() const override { return m_connected; }
    void disconnectBackend() override { m_connected = false; }
    bool isDirectAccess() const override { return true; }

    bool exec(const QString &workDir, const QString &program, const QStringList &args,
              ExecResult &result, qint64 maxBytes = 8 * 1024 * 1024) override;
    QString execError() const override { return m_lastError; }

    bool listDir(const QString &path, QVector<FileEntry> &out) override;

    bool downloadFile(const QString &remotePath, const QString &localPath,
                       const ProgressCallback &onProgress = nullptr,
                       const CancelCallback &onCancelRequested = nullptr) override;
    bool uploadFile(const QString &localPath, const QString &remotePath,
                     const ProgressCallback &onProgress = nullptr,
                     const CancelCallback &onCancelRequested = nullptr) override;

    bool createEmptyFile(const QString &path) override;
    bool removeFile(const QString &path) override;
    bool createDir(const QString &path) override;
    bool removeDirRecursive(const QString &path) override;
    bool rename(const QString &from, const QString &to) override;

private:
    bool m_connected = false;
};
