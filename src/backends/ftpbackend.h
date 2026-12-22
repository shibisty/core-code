#pragma once

#include "filebackend.h"

class QTcpSocket;

// Простой FTP-клиент (без FTPS/TLS, только пассивный режим), реализующий
// общий интерфейс FileBackend. Синхронный/блокирующий, как и SshManager —
// для инструмента такого масштаба это приемлемо.
//
// Разбор ответа на LIST рассчитан на типичный Unix-style вывод (vsftpd,
// proftpd, pure-ftpd и т.п.) — большинство серверов отдают именно такой
// формат. Если ваш сервер отдаёт нестандартный формат листинга — список
// файлов может отображаться некорректно, дайте знать, разберём отдельно.
class FtpBackend : public FileBackend
{
public:
    RemoteStat stat(const QString &path) override;
    void moveToThreadHook(QThread *t) override;
    void abortOperation() override;
    ~FtpBackend() override;

    bool connectUsingProfile(const ConnectionProfile &profile) override
    {
        return connectToHost(profile.host, profile.port, profile.user, profile.password);
    }
    bool connectToHost(const QString &host, int port, const QString &user, const QString &password);

    bool isConnected() const override;
    bool keepAlive() override; // NOOP
    void disconnectBackend() override;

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
    // Отправляет команду на control-соединении и читает один (возможно
    // многострочный) ответ. Возвращает трёхзначный код ответа, 0 при ошибке
    // соединения/таймауте.
    int sendCommand(const QString &cmd, QString *responseText = nullptr);
    int readResponse(QString *responseText = nullptr);

    // Открывает пассивное data-соединение (PASV), возвращает nullptr при ошибке.
    QTcpSocket *openPassiveDataConnection();

    QVector<FileEntry> parseUnixListing(const QByteArray &listing) const;

    QTcpSocket *m_control = nullptr;
    bool m_connected = false;
};
