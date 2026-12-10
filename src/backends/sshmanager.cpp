#include "sshmanager.h"
#include <cerrno>

#include <QElapsedTimer>

#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QDir>
#include <QDateTime>
#include <QStandardPaths>
#include <cstring>

#include <openssl/rsa.h>
#include <openssl/bn.h>
#include <openssl/pem.h>
#include <openssl/bio.h>

// Читает SSH-строку (4-байтная big-endian длина + данные) из буфера,
// сдвигая pos. Используется для разбора публичного/приватного блобов .ppk.
static QByteArray sshReadString(const QByteArray &data, int &pos)
{
    if (pos + 4 > data.size())
        return QByteArray();
    quint32 len = (quint8(data[pos]) << 24) | (quint8(data[pos + 1]) << 16) |
                  (quint8(data[pos + 2]) << 8) | quint8(data[pos + 3]);
    pos += 4;
    if (pos + int(len) > data.size())
        return QByteArray();
    QByteArray result = data.mid(pos, int(len));
    pos += int(len);
    return result;
}

SshManager::SshManager(QObject *parent) : QObject(parent)
{
    libssh2_init(0);
}

SshManager::~SshManager()
{
    disconnectFromHost();
    libssh2_exit();
}

void SshManager::setSftpError(const QString &context)
{
    char *errmsg = nullptr;
    int errlen = 0;
    if (m_session)
        libssh2_session_last_error(m_session, &errmsg, &errlen, 0);
    m_lastError = QStringLiteral("%1: %2").arg(context,
        errmsg ? QString::fromUtf8(errmsg, errlen) : QStringLiteral("unknown error"));
}

void SshManager::setSocketError(const QString &context)
{
#ifdef _WIN32
    const int code = WSAGetLastError();
#else
    const int code = errno;
#endif
    m_lastError = QStringLiteral("%1: socket error (code %2)").arg(context).arg(code);
}

QString SshManager::findPuttygen() const
{
    // Сначала ищем в PATH (работает одинаково на всех платформах)
#ifdef _WIN32
    QString found = QStandardPaths::findExecutable("puttygen.exe");
#else
    QString found = QStandardPaths::findExecutable("puttygen");
#endif
    if (!found.isEmpty())
        return found;

#ifdef _WIN32
    // Типичные пути установки PuTTY на Windows
    const QStringList candidates = {
        "C:/Program Files/PuTTY/puttygen.exe",
        "C:/Program Files (x86)/PuTTY/puttygen.exe",
    };
    for (const QString &c : candidates) {
        if (QFile::exists(c))
            return c;
    }
#endif
    // На Linux/macOS puttygen обычно ставится пакетом putty-tools —
    // если он есть в PATH, найдётся выше; иначе .ppk-ключи там редкость.
    return QString();
}

QString SshManager::convertPpkNative(const QString &keyPath)
{
    QFile f(keyPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();

    QStringList lines;
    while (!f.atEnd())
        lines << QString::fromUtf8(f.readLine()).trimmed();
    f.close();

    if (lines.isEmpty() || !lines[0].startsWith("PuTTY-User-Key-File"))
        return QString(); // не .ppk формат

    QString algo;
    int colon = lines[0].indexOf(':');
    if (colon >= 0)
        algo = lines[0].mid(colon + 1).trimmed();

    if (algo != "ssh-rsa")
        return QString(); // нативно поддерживаем пока только RSA — остальное отдадим puttygen

    QString encryption;
    for (const QString &line : lines) {
        if (line.startsWith("Encryption:")) {
            encryption = line.mid(QString("Encryption:").size()).trimmed();
            break;
        }
    }
    if (encryption != "none")
        return QString(); // ключи с паролем нативно не разбираем — пусть попробует puttygen

    auto readSection = [&](const QString &prefix) -> QByteArray {
        for (int i = 0; i < lines.size(); ++i) {
            if (lines[i].startsWith(prefix)) {
                bool ok = false;
                int count = lines[i].mid(prefix.size()).trimmed().toInt(&ok);
                if (!ok) return QByteArray();
                QByteArray b64;
                for (int j = i + 1; j < i + 1 + count && j < lines.size(); ++j)
                    b64 += lines[j].toUtf8();
                return QByteArray::fromBase64(b64);
            }
        }
        return QByteArray();
    };

    QByteArray pubBlob = readSection("Public-Lines:");
    QByteArray privBlob = readSection("Private-Lines:");
    if (pubBlob.isEmpty() || privBlob.isEmpty())
        return QString();

    int pos = 0;
    QByteArray algoName = sshReadString(pubBlob, pos);
    QByteArray eBytes = sshReadString(pubBlob, pos);
    QByteArray nBytes = sshReadString(pubBlob, pos);
    if (algoName != "ssh-rsa" || eBytes.isEmpty() || nBytes.isEmpty())
        return QString();

    int ppos = 0;
    QByteArray dBytes = sshReadString(privBlob, ppos);
    QByteArray pBytes = sshReadString(privBlob, ppos);
    QByteArray qBytes = sshReadString(privBlob, ppos);
    QByteArray iqmpBytes = sshReadString(privBlob, ppos);
    if (dBytes.isEmpty() || pBytes.isEmpty() || qBytes.isEmpty() || iqmpBytes.isEmpty())
        return QString();

    BIGNUM *n = BN_bin2bn(reinterpret_cast<const unsigned char *>(nBytes.constData()), nBytes.size(), nullptr);
    BIGNUM *e = BN_bin2bn(reinterpret_cast<const unsigned char *>(eBytes.constData()), eBytes.size(), nullptr);
    BIGNUM *d = BN_bin2bn(reinterpret_cast<const unsigned char *>(dBytes.constData()), dBytes.size(), nullptr);
    BIGNUM *p = BN_bin2bn(reinterpret_cast<const unsigned char *>(pBytes.constData()), pBytes.size(), nullptr);
    BIGNUM *q = BN_bin2bn(reinterpret_cast<const unsigned char *>(qBytes.constData()), qBytes.size(), nullptr);
    BIGNUM *iqmp = BN_bin2bn(reinterpret_cast<const unsigned char *>(iqmpBytes.constData()), iqmpBytes.size(), nullptr);

    if (!n || !e || !d || !p || !q || !iqmp) {
        m_lastError = "Не удалось разобрать числа ключа .ppk";
        return QString();
    }

    RSA *rsa = RSA_new();
    RSA_set0_key(rsa, n, e, d);    // rsa забирает владение n, e, d
    RSA_set0_factors(rsa, p, q);   // rsa забирает владение p, q

    BN_CTX *ctx = BN_CTX_new();
    BIGNUM *p1 = BN_dup(p);
    BIGNUM *q1 = BN_dup(q);
    BN_sub_word(p1, 1);
    BN_sub_word(q1, 1);
    BIGNUM *dmp1 = BN_new();
    BIGNUM *dmq1 = BN_new();
    BN_mod(dmp1, d, p1, ctx);
    BN_mod(dmq1, d, q1, ctx);
    RSA_set0_crt_params(rsa, dmp1, dmq1, iqmp); // rsa забирает владение dmp1, dmq1, iqmp
    BN_free(p1);
    BN_free(q1);
    BN_CTX_free(ctx);

    QString tempPath = QDir::temp().filePath(
        QString("sshkey_%1.pem").arg(QDateTime::currentMSecsSinceEpoch()));

    bool ok = false;
    BIO *bio = BIO_new_file(tempPath.toLocal8Bit().constData(), "w");
    if (bio) {
        ok = PEM_write_bio_RSAPrivateKey(bio, rsa, nullptr, nullptr, 0, nullptr, nullptr) == 1;
        BIO_free(bio);
    }
    RSA_free(rsa);

    if (!ok) {
        m_lastError = "Не удалось записать сконвертированный ключ во временный файл";
        return QString();
    }

    m_convertedKeyTempPath = tempPath;
    return tempPath;
}

QString SshManager::preparePrivateKey(const QString &keyPath)
{
    QFileInfo info(keyPath);
    if (info.suffix().compare("ppk", Qt::CaseInsensitive) != 0)
        return keyPath; // не .ppk — используем как есть

    // Сначала пробуем разобрать сами, без внешних утилит (работает для
    // незашифрованных RSA-ключей — самый частый случай)
    QString native = convertPpkNative(keyPath);
    if (!native.isEmpty())
        return native;

    // Не получилось (ключ зашифрован или не RSA) — пробуем puttygen как запасной вариант
    QString puttygen = findPuttygen();
    if (puttygen.isEmpty()) {
        if (m_lastError.isEmpty()) {
            m_lastError = "Ключ в формате .ppk, но puttygen.exe не найден, а автоматический разбор "
                           "не сработал (ключ зашифрован или не RSA). Установите PuTTY "
                           "или экспортируйте ключ в OpenSSH-формат вручную через PuTTYgen.";
        }
        return QString();
    }

    QString tempPath = QDir::temp().filePath(
        QString("sshkey_%1.pem").arg(QDateTime::currentMSecsSinceEpoch()));

    QProcess proc;
    proc.start(puttygen, {keyPath, "-O", "private-openssh", "-o", tempPath});
    if (!proc.waitForFinished(15000)) {
        m_lastError = "puttygen не отвечает (таймаут конвертации .ppk).";
        return QString();
    }
    if (proc.exitCode() != 0 || !QFile::exists(tempPath)) {
        m_lastError = "Не удалось сконвертировать .ppk ключ: " +
                       QString::fromLocal8Bit(proc.readAllStandardError());
        return QString();
    }

    m_convertedKeyTempPath = tempPath;
    return tempPath;
}

bool SshManager::connectToHost(const QString &host, int port, const QString &user,
                                const QString &password, const QString &keyPath)
{
    disconnectFromHost();

#ifdef _WIN32
    WSADATA wsadata;
    WSAStartup(MAKEWORD(2, 2), &wsadata);
#endif

    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = nullptr;

    const QByteArray hostUtf8 = host.toUtf8();
    const QByteArray portUtf8 = QByteArray::number(port);

    if (getaddrinfo(hostUtf8.constData(), portUtf8.constData(), &hints, &res) != 0) {
        m_lastError = QStringLiteral("Не удалось разрешить хост %1").arg(host);
        return false;
    }

    m_sock = static_cast<int>(socket(res->ai_family, res->ai_socktype, res->ai_protocol));
    if (m_sock < 0) {
        freeaddrinfo(res);
        setSocketError("socket()");
        return false;
    }

    if (::connect(m_sock, res->ai_addr, static_cast<int>(res->ai_addrlen)) != 0) {
        freeaddrinfo(res);
        setSocketError("connect()");
#ifdef _WIN32
        closesocket(m_sock);
#else
        close(m_sock);
#endif
        m_sock = -1;
        return false;
    }
    freeaddrinfo(res);

    m_session = libssh2_session_init();
    if (!m_session) {
        m_lastError = "Не удалось создать SSH сессию";
        return false;
    }

    libssh2_session_set_blocking(m_session, 1);

    if (libssh2_session_handshake(m_session, m_sock) != 0) {
        setSftpError("SSH handshake");
        disconnectFromHost();
        return false;
    }

    int authRc = -1;
    if (!keyPath.isEmpty()) {
        QString usableKeyPath = preparePrivateKey(keyPath);
        if (usableKeyPath.isEmpty()) {
            disconnectFromHost(); // m_lastError уже установлен в preparePrivateKey
            return false;
        }

        const QString privKey = usableKeyPath;
        const QString pubKey = usableKeyPath + ".pub";
        const QByteArray userUtf8 = user.toUtf8();
        const QByteArray passUtf8 = password.toUtf8(); // passphrase
        authRc = libssh2_userauth_publickey_fromfile(
            m_session, userUtf8.constData(),
            QFile::exists(pubKey) ? pubKey.toUtf8().constData() : nullptr,
            privKey.toUtf8().constData(),
            passUtf8.isEmpty() ? nullptr : passUtf8.constData());
    } else {
        const QByteArray userUtf8 = user.toUtf8();
        const QByteArray passUtf8 = password.toUtf8();
        authRc = libssh2_userauth_password(m_session, userUtf8.constData(), passUtf8.constData());
    }

    if (authRc != 0) {
        setSftpError("Аутентификация не удалась");
        disconnectFromHost();
        return false;
    }

    m_sftp = libssh2_sftp_init(m_session);
    if (!m_sftp) {
        setSftpError("Не удалось инициализировать SFTP");
        disconnectFromHost();
        return false;
    }

    return true;
}

void SshManager::disconnectFromHost()
{
    shellClose();
    if (m_sftp) {
        libssh2_sftp_shutdown(m_sftp);
        m_sftp = nullptr;
    }
    if (m_session) {
        libssh2_session_disconnect(m_session, "bye");
        libssh2_session_free(m_session);
        m_session = nullptr;
    }
    if (m_sock >= 0) {
#ifdef _WIN32
        closesocket(m_sock);
#else
        close(m_sock);
#endif
        m_sock = -1;
    }
    if (!m_convertedKeyTempPath.isEmpty()) {
        QFile::remove(m_convertedKeyTempPath);
        m_convertedKeyTempPath.clear();
    }
}

bool SshManager::listDir(const QString &remotePath, QVector<FileEntry> &out)
{
    out.clear();
    if (!m_sftp) {
        m_lastError = "Нет активного SFTP соединения";
        return false;
    }

    const QByteArray pathUtf8 = remotePath.toUtf8();
    LIBSSH2_SFTP_HANDLE *handle =
        libssh2_sftp_opendir(m_sftp, pathUtf8.constData());
    if (!handle) {
        setSftpError(QStringLiteral("Не удалось открыть директорию %1").arg(remotePath));
        return false;
    }

    char buf[1024];
    LIBSSH2_SFTP_ATTRIBUTES attrs;
    int rc;
    while ((rc = libssh2_sftp_readdir(handle, buf, sizeof(buf), &attrs)) > 0) {
        QString name = QString::fromUtf8(buf, rc);
        if (name == "." || name == "..")
            continue;

        FileEntry entry;
        entry.name = name;
        entry.isDir = LIBSSH2_SFTP_S_ISDIR(attrs.permissions);
        entry.size = (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE) ? static_cast<qint64>(attrs.filesize) : 0;
        out.push_back(entry);
    }

    libssh2_sftp_closedir(handle);

    std::sort(out.begin(), out.end(), [](const FileEntry &a, const FileEntry &b) {
        if (a.isDir != b.isDir) return a.isDir > b.isDir;
        return a.name.toLower() < b.name.toLower();
    });

    return true;
}

bool SshManager::downloadFile(const QString &remotePath, const QString &localPath,
                               const ProgressCallback &onProgress,
                               const CancelCallback &onCancelRequested)
{
    if (!m_sftp) {
        m_lastError = "Нет активного SFTP соединения";
        return false;
    }

    const QByteArray remoteUtf8 = remotePath.toUtf8();
    LIBSSH2_SFTP_HANDLE *handle = libssh2_sftp_open(
        m_sftp, remoteUtf8.constData(), LIBSSH2_FXF_READ, 0);
    if (!handle) {
        setSftpError(QStringLiteral("Не удалось открыть файл %1").arg(remotePath));
        return false;
    }

    QFile local(localPath);
    if (!local.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        libssh2_sftp_close(handle);
        m_lastError = QStringLiteral("Не удалось создать локальный файл %1").arg(localPath);
        return false;
    }

    // Буфер побольше (1 МБ) — на файлах в сотни МБ/единицы ГБ ощутимо быстрее,
    // чем гонять по 32 КБ за системный вызов.
    QByteArray buf(1 << 20, Qt::Uninitialized);
    ssize_t n;
    qint64 totalDone = 0;
    bool ok = true;
    while ((n = libssh2_sftp_read(handle, buf.data(), buf.size())) > 0) {
        if (local.write(buf.constData(), n) != n) {
            ok = false;
            m_lastError = "Не удалось записать на локальный диск (закончилось место?)";
            break;
        }
        totalDone += n;
        if (onProgress)
            onProgress(totalDone);
        if (onCancelRequested && onCancelRequested()) {
            ok = false;
            m_lastError = "Отменено пользователем";
            break;
        }
    }
    if (n < 0 && ok) {
        setSftpError("Ошибка чтения по SFTP");
        ok = false;
    }

    local.close();
    libssh2_sftp_close(handle);
    if (!ok)
        QFile::remove(localPath); // не оставляем недокачанный огрызок файла
    return ok;
}

bool SshManager::uploadFile(const QString &localPath, const QString &remotePath,
                             const ProgressCallback &onProgress,
                             const CancelCallback &onCancelRequested)
{
    if (!m_sftp) {
        m_lastError = "Нет активного SFTP соединения";
        return false;
    }

    QFile local(localPath);
    if (!local.open(QIODevice::ReadOnly)) {
        m_lastError = QStringLiteral("Не удалось открыть локальный файл %1").arg(localPath);
        return false;
    }

    const QByteArray remoteUtf8 = remotePath.toUtf8();
    LIBSSH2_SFTP_HANDLE *handle = libssh2_sftp_open(
        m_sftp, remoteUtf8.constData(),
        LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC,
        LIBSSH2_SFTP_S_IRUSR | LIBSSH2_SFTP_S_IWUSR |
        LIBSSH2_SFTP_S_IRGRP | LIBSSH2_SFTP_S_IROTH);
    if (!handle) {
        setSftpError(QStringLiteral("Не удалось создать файл на сервере %1").arg(remotePath));
        return false;
    }

    QByteArray chunk;
    qint64 totalDone = 0;
    bool ok = true;
    while (!local.atEnd()) {
        chunk = local.read(1 << 20); // 1 МБ за раз
        const char *ptr = chunk.constData();
        qint64 remaining = chunk.size();
        while (remaining > 0) {
            ssize_t written = libssh2_sftp_write(handle, ptr, static_cast<size_t>(remaining));
            if (written < 0) {
                setSftpError("Ошибка записи по SFTP");
                ok = false;
                break;
            }
            ptr += written;
            remaining -= written;
            totalDone += written;
        }
        if (!ok) break;
        if (onProgress)
            onProgress(totalDone);
        if (onCancelRequested && onCancelRequested()) {
            ok = false;
            m_lastError = "Отменено пользователем";
            break;
        }
    }

    libssh2_sftp_close(handle);
    return ok;
}

bool SshManager::createEmptyFile(const QString &remotePath)
{
    if (!m_sftp) {
        m_lastError = "Нет активного SFTP соединения";
        return false;
    }
    const QByteArray remoteUtf8 = remotePath.toUtf8();
    LIBSSH2_SFTP_HANDLE *handle = libssh2_sftp_open(
        m_sftp, remoteUtf8.constData(),
        LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_EXCL,
        LIBSSH2_SFTP_S_IRUSR | LIBSSH2_SFTP_S_IWUSR |
        LIBSSH2_SFTP_S_IRGRP | LIBSSH2_SFTP_S_IROTH);
    if (!handle) {
        setSftpError(QStringLiteral("Не удалось создать файл %1").arg(remotePath));
        return false;
    }
    libssh2_sftp_close(handle);
    return true;
}

bool SshManager::removeFile(const QString &remotePath)
{
    if (!m_sftp) {
        m_lastError = "Нет активного SFTP соединения";
        return false;
    }
    const QByteArray remoteUtf8 = remotePath.toUtf8();
    if (libssh2_sftp_unlink(m_sftp, remoteUtf8.constData()) != 0) {
        setSftpError(QStringLiteral("Не удалось удалить файл %1").arg(remotePath));
        return false;
    }
    return true;
}

bool SshManager::createDir(const QString &remotePath)
{
    if (!m_sftp) {
        m_lastError = "Нет активного SFTP соединения";
        return false;
    }
    const QByteArray remoteUtf8 = remotePath.toUtf8();
    if (libssh2_sftp_mkdir(m_sftp, remoteUtf8.constData(),
                            LIBSSH2_SFTP_S_IRWXU | LIBSSH2_SFTP_S_IRGRP |
                            LIBSSH2_SFTP_S_IXGRP | LIBSSH2_SFTP_S_IROTH |
                            LIBSSH2_SFTP_S_IXOTH) != 0) {
        setSftpError(QStringLiteral("Не удалось создать директорию %1").arg(remotePath));
        return false;
    }
    return true;
}

bool SshManager::removeDirRecursive(const QString &remotePath)
{
    if (!m_sftp) {
        m_lastError = "Нет активного SFTP соединения";
        return false;
    }

    QVector<FileEntry> entries;
    if (!listDir(remotePath, entries))
        return false;

    for (const auto &e : entries) {
        const QString childPath = remotePath + "/" + e.name;
        if (e.isDir) {
            if (!removeDirRecursive(childPath))
                return false;
        } else {
            if (!removeFile(childPath))
                return false;
        }
    }

    const QByteArray remoteUtf8 = remotePath.toUtf8();
    if (libssh2_sftp_rmdir(m_sftp, remoteUtf8.constData()) != 0) {
        setSftpError(QStringLiteral("Не удалось удалить директорию %1").arg(remotePath));
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------
// Запуск команды (exec-канал) — используется для git
// ---------------------------------------------------------------------

static QString shellQuote(const QString &s)
{
    QString r = s;
    r.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + r + QLatin1Char('\'');
}

static void waitForSocket(int sock, int ms)
{
    fd_set fds;
    FD_ZERO(&fds);
#ifdef _WIN32
    FD_SET(static_cast<SOCKET>(sock), &fds);
#else
    FD_SET(sock, &fds);
#endif
    timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = ms * 1000;
#ifdef _WIN32
    select(0, &fds, nullptr, nullptr, &tv);
#else
    select(sock + 1, &fds, nullptr, nullptr, &tv);
#endif
}

bool SshManager::exec(const QString &workDir, const QString &program, const QStringList &args,
                      ExecResult &result, qint64 maxBytes)
{
    result = ExecResult();
    if (!m_session) {
        m_lastError = QStringLiteral("Not connected");
        return false;
    }

    QString cmd;
    if (!workDir.isEmpty())
        cmd += QStringLiteral("cd ") + shellQuote(workDir) + QStringLiteral(" && ");
    cmd += shellQuote(program);
    for (const QString &a : args)
        cmd += QLatin1Char(' ') + shellQuote(a);

    LIBSSH2_CHANNEL *ch = libssh2_channel_open_session(m_session);
    if (!ch) {
        setSocketError(QStringLiteral("Open exec channel"));
        return false;
    }
    const QByteArray cmdUtf8 = cmd.toUtf8();
    if (libssh2_channel_exec(ch, cmdUtf8.constData()) != 0) {
        setSocketError(QStringLiteral("Exec"));
        libssh2_channel_free(ch);
        return false;
    }

    // stdout и stderr читаем вперемешку в неблокирующем режиме — иначе
    // полное окно stderr остановит программу, пока мы ждём stdout.
    constexpr int kTimeoutMs = 60000;
    constexpr qint64 kMaxErr = 1024 * 1024;
    libssh2_session_set_blocking(m_session, 0);
    QElapsedTimer timer;
    timer.start();
    bool timedOut = false;
    char buf[16384];
    for (;;) {
        bool got = false;
        const auto n = libssh2_channel_read(ch, buf, sizeof buf);
        if (n > 0) {
            got = true;
            if (result.out.size() < maxBytes)
                result.out.append(buf, static_cast<int>(n));
            else
                result.truncated = true;
        }
        const auto e = libssh2_channel_read_stderr(ch, buf, sizeof buf);
        if (e > 0) {
            got = true;
            if (result.err.size() < kMaxErr)
                result.err.append(buf, static_cast<int>(e));
        }
        if (result.truncated)
            break;
        if (got)
            continue;
        if (libssh2_channel_eof(ch))
            break;
        if ((n < 0 && n != LIBSSH2_ERROR_EAGAIN) || (e < 0 && e != LIBSSH2_ERROR_EAGAIN))
            break;
        if (timer.elapsed() > kTimeoutMs) {
            timedOut = true;
            break;
        }
        waitForSocket(m_sock, 50);
    }
    libssh2_session_set_blocking(m_session, 1);

    libssh2_channel_close(ch);
    libssh2_channel_wait_closed(ch);
    result.exitCode = libssh2_channel_get_exit_status(ch);
    libssh2_channel_free(ch);

    if (timedOut) {
        m_lastError = QStringLiteral("Command timed out");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------
// Интерактивная оболочка (терминал)
// ---------------------------------------------------------------------

bool SshManager::shellOpen(int cols, int rows)
{
    if (!m_session) {
        m_lastError = QStringLiteral("Not connected");
        return false;
    }
    shellClose();
    m_shell = libssh2_channel_open_session(m_session);
    if (!m_shell) {
        setSocketError(QStringLiteral("Open shell channel"));
        return false;
    }
    if (libssh2_channel_request_pty_ex(m_shell, "xterm-256color", 14, nullptr, 0, cols, rows, 0, 0) != 0
        || libssh2_channel_shell(m_shell) != 0) {
        setSocketError(QStringLiteral("Start shell"));
        libssh2_channel_free(m_shell);
        m_shell = nullptr;
        return false;
    }
    libssh2_session_set_blocking(m_session, 0);
    return true;
}

int SshManager::shellPoll(QByteArray &out, int waitMs)
{
    if (!m_shell)
        return -1;
    char buf[16384];
    const auto n = libssh2_channel_read(m_shell, buf, sizeof buf);
    if (n > 0) {
        out.append(buf, static_cast<int>(n));
        return 1;
    }
    if (n < 0 && n != LIBSSH2_ERROR_EAGAIN)
        return -1;
    if (libssh2_channel_eof(m_shell))
        return -1;
    waitForSocket(m_sock, waitMs);
    return 0;
}

bool SshManager::shellWrite(const QByteArray &data)
{
    if (!m_shell)
        return false;
    qint64 off = 0;
    int spins = 0;
    while (off < data.size()) {
        const auto n = libssh2_channel_write(m_shell, data.constData() + off, static_cast<size_t>(data.size() - off));
        if (n == LIBSSH2_ERROR_EAGAIN) {
            if (++spins > 300)
                return false;
            waitForSocket(m_sock, 10);
            continue;
        }
        if (n < 0)
            return false;
        off += n;
        spins = 0;
    }
    return true;
}

void SshManager::shellResize(int cols, int rows)
{
    if (!m_shell)
        return;
    for (int i = 0; i < 50; ++i) {
        if (libssh2_channel_request_pty_size_ex(m_shell, cols, rows, 0, 0) != LIBSSH2_ERROR_EAGAIN)
            break;
        waitForSocket(m_sock, 10);
    }
}

void SshManager::shellClose()
{
    if (!m_shell)
        return;
    if (m_session) {
        libssh2_session_set_blocking(m_session, 1);
        libssh2_channel_close(m_shell);
    }
    libssh2_channel_free(m_shell);
    m_shell = nullptr;
}
