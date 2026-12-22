#pragma once

#include <QObject>
#include <QString>
#include <QVector>
#include <QElapsedTimer>
#include <functional>
#include <libssh2.h>
#include <libssh2_sftp.h>
#include "filebackend.h"
#include "commandexecutor.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#endif

// Обёртка над libssh2, реализующая общий интерфейс FileBackend: одно
// SSH+SFTP соединение на объект. Все методы синхронные (блокирующие) —
// вызывать из UI-потока для такого инструмента приемлемо, но при желании
// можно перенести вызовы в QtConcurrent::run / отдельный поток, чтобы не
// подвешивать GUI на медленных сетях.
class SshManager : public QObject, public FileBackend, public CommandExecutor
{
    Q_OBJECT
public:
    RemoteStat stat(const QString &path) override;
    void moveToThreadHook(QThread *t) override { moveToThread(t); }
    void abortOperation() override;
    explicit SshManager(QObject *parent = nullptr);
    ~SshManager() override;

    bool connectUsingProfile(const ConnectionProfile &profile) override
    {
        return connectToHost(profile.host, profile.port, profile.user, profile.password, profile.keyPath);
    }

    // Подключение по паролю. Если keyPath не пустой — используется
    // публичный/приватный ключ (password трактуется как passphrase к ключу).
    bool connectToHost(const QString &host, int port, const QString &user,
                        const QString &password, const QString &keyPath = QString());

    void disconnectFromHost();
    void disconnectBackend() override { disconnectFromHost(); }
    bool isConnected() const override { return m_session != nullptr && !m_lost; }
    bool keepAlive() override;

    // Список файлов/папок в директории remotePath (без рекурсии).
    bool listDir(const QString &remotePath, QVector<FileEntry> &out) override;

    bool downloadFile(const QString &remotePath, const QString &localPath,
                       const ProgressCallback &onProgress = nullptr,
                       const CancelCallback &onCancelRequested = nullptr) override;
    bool uploadFile(const QString &localPath, const QString &remotePath,
                     const ProgressCallback &onProgress = nullptr,
                     const CancelCallback &onCancelRequested = nullptr) override;

    bool createEmptyFile(const QString &remotePath) override;
    bool removeFile(const QString &remotePath) override;

    bool createDir(const QString &remotePath) override;
    bool removeDirRecursive(const QString &remotePath) override;
    bool rename(const QString &from, const QString &to) override;

    // Команда в exec-канале SSH (для git). Блокирующая, с таймаутом.
    bool exec(const QString &workDir, const QString &program, const QStringList &args,
              ExecResult &result, qint64 maxBytes = 8 * 1024 * 1024) override;
    QString execError() const override { return m_lastError; }

    // Интерактивная оболочка с PTY на этом же соединении. Соединение должно
    // быть выделено под неё (после shellOpen сессия — неблокирующая) и
    // использоваться только из одного потока.
    // workDir — папка, в которой запустить оболочку (пусто — домашняя). Первыми
    // байтами вывода приходит ESC ] 7770 ; <PID оболочки> BEL.
    bool shellOpen(int cols, int rows, const QString &workDir = QString());
    // 1 — получены данные (дописаны в out), 0 — пока нет (ждём до waitMs),
    // -1 — оболочка завершилась сама (exit), -2 — соединение оборвалось
    int shellPoll(QByteArray &out, int waitMs);
    // Шлёт keepalive; false — от сервера ничего не было дольше deadAfterMs (тихий обрыв)
    bool shellAlive(int deadAfterMs);
    // Короткая команда (/bin/sh -c) в отдельном канале при открытом терминале; вывод без пробелов по краям
    QString shellQuery(const QString &command, int timeoutMs = 5000);
    bool shellWrite(const QByteArray &data);
    void shellResize(int cols, int rows);
    void shellClose();

private:
    QString preparePrivateKey(const QString &keyPath); // конвертирует .ppk в OpenSSH-формат, если нужно
    QString convertPpkNative(const QString &keyPath);   // разбирает .ppk (v2/v3, RSA, без пароля) сами, через OpenSSL
    QString findPuttygen() const;                        // запасной вариант через puttygen.exe

    void setSftpError(const QString &context);
    void setSocketError(const QString &context);

    int m_sock = -1;
    LIBSSH2_SESSION *m_session = nullptr;
    LIBSSH2_SFTP *m_sftp = nullptr;
    LIBSSH2_CHANNEL *m_shell = nullptr;
    QElapsedTimer m_shellRx; // когда сервер последний раз что-то присылал (для терминала)
    bool m_lost = false; // соединение оборвалось (ошибка сокета/таймаут) — нужен реконнект
    void noteLostConnection();
    QString m_convertedKeyTempPath; // временный OpenSSH-ключ, полученный из .ppk (если был)
};

