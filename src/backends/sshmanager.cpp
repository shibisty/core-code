#include "sshmanager.h"
#ifndef _WIN32
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/select.h>
#endif
#include <QThread>
#include <QCoreApplication>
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
#include <openssl/opensslv.h>
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
#include <openssl/evp.h>
#include <openssl/core_names.h>
#include <openssl/param_build.h>
#include <openssl/encoder.h>
#endif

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

// Ошибка из-за обрыва связи, а не из-за самой операции (нет файла, нет прав…)?
void SshManager::noteLostConnection()
{
    if (!m_session)
        return;
    switch (libssh2_session_last_errno(m_session)) {
    case LIBSSH2_ERROR_SOCKET_SEND:
    case LIBSSH2_ERROR_SOCKET_RECV:
    case LIBSSH2_ERROR_SOCKET_DISCONNECT:
    case LIBSSH2_ERROR_SOCKET_TIMEOUT:
    case LIBSSH2_ERROR_TIMEOUT:
    case LIBSSH2_ERROR_BAD_SOCKET:
        m_lost = true;
        break;
    case LIBSSH2_ERROR_SFTP_PROTOCOL:
        if (m_sftp) {
            const unsigned long fx = libssh2_sftp_last_error(m_sftp);
            if (fx == LIBSSH2_FX_NO_CONNECTION || fx == LIBSSH2_FX_CONNECTION_LOST)
                m_lost = true;
        }
        break;
    default:
        break;
    }
}

bool SshManager::keepAlive()
{
    if (!isConnected())
        return false;
    // Сервер закрыл соединение (перезагрузка, kill, обрыв VPN с RST)? Сокет тогда
    // «читается», а recv с MSG_PEEK возвращает 0 или ошибку — данные при этом не трогаем.
    fd_set rfds;
    FD_ZERO(&rfds);
#ifdef _WIN32
    FD_SET(static_cast<SOCKET>(m_sock), &rfds);
#else
    FD_SET(m_sock, &rfds);
#endif
    timeval tv{0, 0};
    if (select(m_sock + 1, &rfds, nullptr, nullptr, &tv) > 0) {
        char c;
#ifdef _WIN32
        const int n = recv(static_cast<SOCKET>(m_sock), &c, 1, MSG_PEEK);
        const bool wouldBlock = n < 0 && WSAGetLastError() == WSAEWOULDBLOCK;
#else
        const int n = int(recv(m_sock, &c, 1, MSG_PEEK | MSG_DONTWAIT));
        const bool wouldBlock = n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
#endif
        if (n == 0 || (n < 0 && !wouldBlock)) {
            m_lost = true;
            return false;
        }
    }
    // Иначе — keepalive@openssh.com: держит соединение открытым для роутеров/NAT
    // и при «тихом» обрыве даёт ошибку отправки
    int next = 0;
    const int rc = libssh2_keepalive_send(m_session, &next);
    if (rc < 0 && rc != LIBSSH2_ERROR_EAGAIN)
        m_lost = true;
    return !m_lost;
}

void SshManager::setSftpError(const QString &context)
{
    noteLostConnection();
    char *errmsg = nullptr;
    int errlen = 0;
    if (m_session)
        libssh2_session_last_error(m_session, &errmsg, &errlen, 0);
    m_lastError = QStringLiteral("%1: %2").arg(context,
        errmsg ? QString::fromUtf8(errmsg, errlen) : QStringLiteral("unknown error"));
}

void SshManager::setSocketError(const QString &context)
{
    noteLostConnection();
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

    auto bn = [](const QByteArray &b) {
        return BN_bin2bn(reinterpret_cast<const unsigned char *>(b.constData()), int(b.size()), nullptr);
    };
    BIGNUM *n = bn(nBytes), *e = bn(eBytes), *d = bn(dBytes);
    BIGNUM *p = bn(pBytes), *q = bn(qBytes), *iqmp = bn(iqmpBytes);
    BIGNUM *dmp1 = BN_new(), *dmq1 = BN_new();
    auto freeAll = [&] {
        for (BIGNUM *x : {n, e, d, p, q, iqmp, dmp1, dmq1})
            BN_clear_free(x);
    };
    if (!n || !e || !d || !p || !q || !iqmp || !dmp1 || !dmq1) {
        freeAll();
        m_lastError = QCoreApplication::translate("Backend", "Cannot read the numbers of the .ppk key");
        return QString();
    }

    // .ppk не хранит d mod (p-1) и d mod (q-1): считаем сами
    {
        BN_CTX *ctx = BN_CTX_new();
        BIGNUM *p1 = BN_dup(p), *q1 = BN_dup(q);
        BN_sub_word(p1, 1);
        BN_sub_word(q1, 1);
        BN_mod(dmp1, d, p1, ctx);
        BN_mod(dmq1, d, q1, ctx);
        BN_free(p1);
        BN_free(q1);
        BN_CTX_free(ctx);
    }

    QString tempPath = QDir::temp().filePath(
        QString("sshkey_%1.pem").arg(QDateTime::currentMSecsSinceEpoch()));

    bool ok = false;
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    // OpenSSL 3: ключ собирается из параметров, RSA_* устарели
    EVP_PKEY *pkey = nullptr;
    OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
    OSSL_PARAM *params = nullptr;
    if (bld
        && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_N, n)
        && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_E, e)
        && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_D, d)
        && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_FACTOR1, p)
        && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_FACTOR2, q)
        && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_EXPONENT1, dmp1)
        && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_EXPONENT2, dmq1)
        && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_COEFFICIENT1, iqmp))
        params = OSSL_PARAM_BLD_to_param(bld);
    if (params) {
        if (EVP_PKEY_CTX *pctx = EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr)) {
            if (EVP_PKEY_fromdata_init(pctx) == 1)
                EVP_PKEY_fromdata(pctx, &pkey, EVP_PKEY_KEYPAIR, params);
            EVP_PKEY_CTX_free(pctx);
        }
    }
    OSSL_PARAM_free(params);
    OSSL_PARAM_BLD_free(bld);
    freeAll();
    if (pkey) {
        if (BIO *bio = BIO_new_file(tempPath.toLocal8Bit().constData(), "w")) {
            // "type-specific" = традиционный "BEGIN RSA PRIVATE KEY", как раньше
            if (OSSL_ENCODER_CTX *ectx = OSSL_ENCODER_CTX_new_for_pkey(
                    pkey, OSSL_KEYMGMT_SELECT_KEYPAIR, "PEM", "type-specific", nullptr)) {
                ok = OSSL_ENCODER_to_bio(ectx, bio) == 1;
                OSSL_ENCODER_CTX_free(ectx);
            }
            BIO_free(bio);
        }
        EVP_PKEY_free(pkey);
    }
#else
    RSA *rsa = RSA_new();
    RSA_set0_key(rsa, n, e, d);                 // rsa забирает владение
    RSA_set0_factors(rsa, p, q);
    RSA_set0_crt_params(rsa, dmp1, dmq1, iqmp);
    if (BIO *bio = BIO_new_file(tempPath.toLocal8Bit().constData(), "w")) {
        ok = PEM_write_bio_RSAPrivateKey(bio, rsa, nullptr, nullptr, 0, nullptr, nullptr) == 1;
        BIO_free(bio);
    }
    RSA_free(rsa);
#endif
    if (!ok)
        QFile::remove(tempPath);

    if (!ok) {
        m_lastError = QCoreApplication::translate("Backend", "Cannot write the converted key to a temporary file");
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
            m_lastError = QCoreApplication::translate("Backend", "The key is in .ppk format, puttygen.exe was not found and the built-in conversion failed (the key is encrypted or not RSA). Install PuTTY or export the key to OpenSSH format with PuTTYgen.");
        }
        return QString();
    }

    QString tempPath = QDir::temp().filePath(
        QString("sshkey_%1.pem").arg(QDateTime::currentMSecsSinceEpoch()));

    QProcess proc;
    proc.start(puttygen, {keyPath, "-O", "private-openssh", "-o", tempPath});
    if (!proc.waitForFinished(15000)) {
        m_lastError = QCoreApplication::translate("Backend", "puttygen does not respond (timed out converting the .ppk key).");
        return QString();
    }
    if (proc.exitCode() != 0 || !QFile::exists(tempPath)) {
        m_lastError = QCoreApplication::translate("Backend", "Cannot convert the .ppk key: ") +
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

    reportStage(QCoreApplication::translate("Connect", "Looking up %1\u2026").arg(host));
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = nullptr;

    const QByteArray hostUtf8 = host.toUtf8();
    const QByteArray portUtf8 = QByteArray::number(port);

    if (getaddrinfo(hostUtf8.constData(), portUtf8.constData(), &hints, &res) != 0) {
        m_lastError = QCoreApplication::translate("Backend", "Cannot resolve host %1").arg(host);
        return false;
    }
    if (connectCancelled()) {
        freeaddrinfo(res);
        m_lastError = QStringLiteral("Cancelled");
        return false;
    }

    // Неблокирующий connect с тайм-аутом по каждому адресу (IPv6, IPv4…):
    // блокирующий ждал бы до 20 с (Windows) или минуты (Linux) и не отменялся
    reportStage(QCoreApplication::translate("Connect", "Connecting to %1:%2\u2026").arg(host).arg(port));
    static const int kConnectTimeoutMs = 15000;
    QString lastErr;
    for (struct addrinfo *ai = res; ai && m_sock < 0; ai = ai->ai_next) {
        int s = static_cast<int>(socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol));
        if (s < 0)
            continue;
#ifdef _WIN32
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
#else
        fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
        int rc = ::connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen));
        bool ok = rc == 0;
        if (!ok) {
#ifdef _WIN32
            const bool inProgress = WSAGetLastError() == WSAEWOULDBLOCK;
#else
            const bool inProgress = errno == EINPROGRESS;
#endif
            QElapsedTimer t;
            t.start();
            while (inProgress && !connectCancelled() && t.elapsed() < kConnectTimeoutMs) {
                fd_set wfds, efds;
                FD_ZERO(&wfds);
                FD_ZERO(&efds);
                FD_SET(s, &wfds);
                FD_SET(s, &efds);
                timeval tv{0, 200 * 1000}; // 200 мс — проверяем отмену
                const int sel = select(s + 1, nullptr, &wfds, &efds, &tv);
                if (sel < 0)
                    break;
                if (sel > 0) {
                    int err = 0;
#ifdef _WIN32
                    int len = sizeof(err);
#else
                    socklen_t len = sizeof(err);
#endif
                    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&err), &len);
                    ok = err == 0;
                    if (!ok)
                        lastErr = QStringLiteral("connect(): socket error (code %1)").arg(err);
                    break;
                }
            }
            if (!ok && lastErr.isEmpty())
                lastErr = connectCancelled() ? QStringLiteral("Cancelled")
                                             : QStringLiteral("connect(): timed out after %1 s").arg(kConnectTimeoutMs / 1000);
        }
        if (ok) {
#ifdef _WIN32
            u_long blocking = 0;
            ioctlsocket(s, FIONBIO, &blocking);
#else
            fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) & ~O_NONBLOCK);
#endif
            m_sock = s;
        } else {
#ifdef _WIN32
            closesocket(s);
#else
            close(s);
#endif
        }
    }
    freeaddrinfo(res);
    if (m_sock < 0) {
        m_lastError = lastErr.isEmpty() ? QStringLiteral("connect(): no usable address for %1").arg(host) : lastErr;
        return false;
    }

    reportStage(QCoreApplication::translate("Connect", "SSH handshake\u2026"));
    m_session = libssh2_session_init();
    if (!m_session) {
        m_lastError = QCoreApplication::translate("Backend", "Cannot create an SSH session");
        return false;
    }

    libssh2_session_set_blocking(m_session, 1);
    // Без тайм-аута операция на «мёртвом» соединении висела бы минутами
    libssh2_session_set_timeout(m_session, 30000);
    m_lost = false;

    if (libssh2_session_handshake(m_session, m_sock) != 0) {
        setSftpError("SSH handshake");
        disconnectFromHost();
        return false;
    }

    if (connectCancelled()) {
        m_lastError = QStringLiteral("Cancelled");
        disconnectFromHost();
        return false;
    }
    reportStage(keyPath.isEmpty() ? QCoreApplication::translate("Connect", "Signing in as %1\u2026").arg(user)
                                  : QCoreApplication::translate("Connect", "Signing in as %1 with a key\u2026").arg(user));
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
        setSftpError(QCoreApplication::translate("Backend", "Authentication failed"));
        disconnectFromHost();
        return false;
    }

    if (connectCancelled()) {
        m_lastError = QStringLiteral("Cancelled");
        disconnectFromHost();
        return false;
    }
    reportStage(QCoreApplication::translate("Connect", "Opening SFTP\u2026"));
    m_sftp = libssh2_sftp_init(m_session);
    if (!m_sftp) {
        setSftpError(QCoreApplication::translate("Backend", "Cannot start SFTP"));
        disconnectFromHost();
        return false;
    }

    // keepalive@openssh.com каждые 30 с (отправляет keepAlive() по таймеру окна).
    // Только после входа: настроенный до рукопожатия, он ломает обмен ключами в libssh2.
    libssh2_keepalive_config(m_session, 1, 15); // таймер окна — раз в 30 с, отправка каждый раз

    return true;
}

void SshManager::abortOperation()
{
    // Из другого потока: только сокет — libssh2 в своём потоке получит ошибку
    // и пометит соединение потерянным (noteLostConnection)
    const int s = m_sock;
    if (s >= 0) {
#ifdef _WIN32
        ::shutdown(s, SD_BOTH);
#else
        ::shutdown(s, SHUT_RDWR);
#endif
    }
}

void SshManager::disconnectFromHost()
{
    shellClose();
    if (m_sftp) {
        if (m_lost)
            libssh2_session_set_timeout(m_session, 2000);
        libssh2_sftp_shutdown(m_sftp);
        m_sftp = nullptr;
    }
    if (m_session) {
        if (!m_lost) // по оборванному соединению прощаться бессмысленно (и долго)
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
        m_lastError = QCoreApplication::translate("Backend", "No active SFTP connection");
        return false;
    }

    const QByteArray pathUtf8 = remotePath.toUtf8();
    LIBSSH2_SFTP_HANDLE *handle =
        libssh2_sftp_opendir(m_sftp, pathUtf8.constData());
    if (!handle) {
        setSftpError(QCoreApplication::translate("Backend", "Cannot open folder %1").arg(remotePath));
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
        m_lastError = QCoreApplication::translate("Backend", "No active SFTP connection");
        return false;
    }

    const QByteArray remoteUtf8 = remotePath.toUtf8();
    LIBSSH2_SFTP_HANDLE *handle = libssh2_sftp_open(
        m_sftp, remoteUtf8.constData(), LIBSSH2_FXF_READ, 0);
    if (!handle) {
        setSftpError(QCoreApplication::translate("Backend", "Cannot open file %1").arg(remotePath));
        return false;
    }

    QFile local(localPath);
    if (!local.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        libssh2_sftp_close(handle);
        m_lastError = QCoreApplication::translate("Backend", "Cannot create local file %1").arg(localPath);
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
            m_lastError = QCoreApplication::translate("Backend", "Cannot write to the local disk (out of space?)");
            break;
        }
        totalDone += n;
        if (onProgress)
            onProgress(totalDone);
        if (onCancelRequested && onCancelRequested()) {
            ok = false;
            m_lastError = QCoreApplication::translate("Backend", "Cancelled by the user");
            break;
        }
    }
    if (n < 0 && ok) {
        setSftpError(QCoreApplication::translate("Backend", "SFTP read error"));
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
        m_lastError = QCoreApplication::translate("Backend", "No active SFTP connection");
        return false;
    }

    QFile local(localPath);
    if (!local.open(QIODevice::ReadOnly)) {
        m_lastError = QCoreApplication::translate("Backend", "Cannot open local file %1").arg(localPath);
        return false;
    }

    const QByteArray remoteUtf8 = remotePath.toUtf8();
    LIBSSH2_SFTP_HANDLE *handle = libssh2_sftp_open(
        m_sftp, remoteUtf8.constData(),
        LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC,
        LIBSSH2_SFTP_S_IRUSR | LIBSSH2_SFTP_S_IWUSR |
        LIBSSH2_SFTP_S_IRGRP | LIBSSH2_SFTP_S_IROTH);
    if (!handle) {
        setSftpError(QCoreApplication::translate("Backend", "Cannot create file on the server %1").arg(remotePath));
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
                setSftpError(QCoreApplication::translate("Backend", "SFTP write error"));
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
            m_lastError = QCoreApplication::translate("Backend", "Cancelled by the user");
            break;
        }
    }

    libssh2_sftp_close(handle);
    return ok;
}

bool SshManager::createEmptyFile(const QString &remotePath)
{
    if (!m_sftp) {
        m_lastError = QCoreApplication::translate("Backend", "No active SFTP connection");
        return false;
    }
    const QByteArray remoteUtf8 = remotePath.toUtf8();
    LIBSSH2_SFTP_HANDLE *handle = libssh2_sftp_open(
        m_sftp, remoteUtf8.constData(),
        LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_EXCL,
        LIBSSH2_SFTP_S_IRUSR | LIBSSH2_SFTP_S_IWUSR |
        LIBSSH2_SFTP_S_IRGRP | LIBSSH2_SFTP_S_IROTH);
    if (!handle) {
        setSftpError(QCoreApplication::translate("Backend", "Cannot create file %1").arg(remotePath));
        return false;
    }
    libssh2_sftp_close(handle);
    return true;
}

bool SshManager::removeFile(const QString &remotePath)
{
    if (!m_sftp) {
        m_lastError = QCoreApplication::translate("Backend", "No active SFTP connection");
        return false;
    }
    const QByteArray remoteUtf8 = remotePath.toUtf8();
    if (libssh2_sftp_unlink(m_sftp, remoteUtf8.constData()) != 0) {
        setSftpError(QCoreApplication::translate("Backend", "Cannot delete file %1").arg(remotePath));
        return false;
    }
    return true;
}

bool SshManager::createDir(const QString &remotePath)
{
    if (!m_sftp) {
        m_lastError = QCoreApplication::translate("Backend", "No active SFTP connection");
        return false;
    }
    const QByteArray remoteUtf8 = remotePath.toUtf8();
    if (libssh2_sftp_mkdir(m_sftp, remoteUtf8.constData(),
                            LIBSSH2_SFTP_S_IRWXU | LIBSSH2_SFTP_S_IRGRP |
                            LIBSSH2_SFTP_S_IXGRP | LIBSSH2_SFTP_S_IROTH |
                            LIBSSH2_SFTP_S_IXOTH) != 0) {
        setSftpError(QCoreApplication::translate("Backend", "Cannot create folder %1").arg(remotePath));
        return false;
    }
    return true;
}

bool SshManager::removeDirRecursive(const QString &remotePath)
{
    if (!m_sftp) {
        m_lastError = QCoreApplication::translate("Backend", "No active SFTP connection");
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
        setSftpError(QCoreApplication::translate("Backend", "Cannot delete folder %1").arg(remotePath));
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

// true — в сокете есть данные (или он закрыт): сервер что-то прислал
static bool waitForSocket(int sock, int ms)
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
    return select(0, &fds, nullptr, nullptr, &tv) > 0;
#else
    return select(sock + 1, &fds, nullptr, nullptr, &tv) > 0;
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
        setSftpError(QStringLiteral("Open exec channel"));
        return false;
    }
    const QByteArray cmdUtf8 = cmd.toUtf8();
    if (libssh2_channel_exec(ch, cmdUtf8.constData()) != 0) {
        setSftpError(QStringLiteral("Exec"));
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
        if (got) {
            timer.restart(); // тайм-аут — по тишине, а не по общей длительности (долгий git push с прогрессом)
            continue;
        }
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

bool SshManager::shellOpen(int cols, int rows, const QString &workDir)
{
    if (!m_session) {
        m_lastError = QStringLiteral("Not connected");
        return false;
    }
    shellClose();
    m_shell = libssh2_channel_open_session(m_session);
    if (!m_shell) {
        setSftpError(QStringLiteral("Open shell channel"));
        return false;
    }
    // Вместо запроса "shell" — команда через /bin/sh (работает и при csh/fish у
    // пользователя): перейти в папку без видимого «cd … && clear», сообщить PID
    // (OSC 7770, терминал его не показывает) и заменить себя login-оболочкой
    // пользователя. exec сохраняет PID — по нему потом узнаём текущую папку.
    static const QString kScript = QStringLiteral(
        "cd -- \"$1\" 2>/dev/null; printf '\\033]7770;%s\\007' \"$$\"; exec \"${SHELL:-/bin/sh}\" -l");
    const QByteArray cmd = (QStringLiteral("exec /bin/sh -c ") + shellQuote(kScript) + QStringLiteral(" sh ")
                            + shellQuote(workDir)).toUtf8();
    if (libssh2_channel_request_pty_ex(m_shell, "xterm-256color", 14, nullptr, 0, cols, rows, 0, 0) != 0
        || libssh2_channel_exec(m_shell, cmd.constData()) != 0) {
        setSftpError(QStringLiteral("Start shell"));
        libssh2_channel_free(m_shell);
        m_shell = nullptr;
        return false;
    }
    libssh2_session_set_blocking(m_session, 0);
    m_shellRx.start();
    return true;
}

int SshManager::shellPoll(QByteArray &out, int waitMs)
{
    if (!m_shell)
        return -2;
    char buf[16384];
    const auto n = libssh2_channel_read(m_shell, buf, sizeof buf);
    if (n > 0) {
        out.append(buf, static_cast<int>(n));
        m_shellRx.restart();
        return 1;
    }
    if (n < 0 && n != LIBSSH2_ERROR_EAGAIN) {
        noteLostConnection();
        return -2;
    }
    if (libssh2_channel_eof(m_shell)) {
        // Оболочку завершил сигнал (перезапуск sshd, перезагрузка сервера) — это
        // обрыв, а не «exit» пользователя
        char *sig = nullptr;
        size_t sigLen = 0;
        libssh2_channel_get_exit_signal(m_shell, &sig, &sigLen, nullptr, nullptr, nullptr, nullptr);
        const bool killed = sig && sigLen > 0;
        if (sig)
            libssh2_free(m_session, sig);
        return killed ? -2 : -1;
    }
    if (waitForSocket(m_sock, waitMs))
        m_shellRx.restart(); // пришёл хотя бы ответ на keepalive — соединение живо
    return 0;
}

bool SshManager::shellAlive(int deadAfterMs)
{
    if (!m_shell || m_lost)
        return false;
    // keepalive@openssh.com с want_reply (см. connect): сервер отвечает, и сокет
    // «оживает». libssh2 сам решает, пора ли отправлять (раз в 15 с).
    int next = 0;
    const int rc = libssh2_keepalive_send(m_session, &next);
    if (rc < 0 && rc != LIBSSH2_ERROR_EAGAIN) {
        noteLostConnection();
        return false;
    }
    if (m_shellRx.elapsed() >= deadAfterMs) {
        m_lost = true; // закрывать будем без прощаний с сервером — он не ответит
        return false;
    }
    return true;
}

QString SshManager::shellQuery(const QString &command, int timeoutMs)
{
    // Короткая команда в отдельном канале, пока открыт терминал (сессия неблокирующая).
    // Данные терминала libssh2 тем временем копит в его канале.
    if (!m_session || !m_shell)
        return QString();
    QElapsedTimer t;
    t.start();
    LIBSSH2_CHANNEL *ch = nullptr;
    while (!(ch = libssh2_channel_open_session(m_session))) {
        if (libssh2_session_last_errno(m_session) != LIBSSH2_ERROR_EAGAIN || t.elapsed() > timeoutMs)
            return QString();
        waitForSocket(m_sock, 20);
    }
    const QByteArray cmd = (QStringLiteral("/bin/sh -c ") + shellQuote(command)).toUtf8();
    int rc;
    while ((rc = libssh2_channel_exec(ch, cmd.constData())) == LIBSSH2_ERROR_EAGAIN && t.elapsed() < timeoutMs)
        waitForSocket(m_sock, 20);
    QByteArray out;
    if (rc == 0) {
        char buf[4096];
        while (t.elapsed() < timeoutMs) {
            const auto n = libssh2_channel_read(ch, buf, sizeof buf);
            if (n > 0) {
                if (out.size() < 65536)
                    out.append(buf, static_cast<int>(n));
                continue;
            }
            if (n < 0 && n != LIBSSH2_ERROR_EAGAIN)
                break;
            if (libssh2_channel_eof(ch))
                break;
            waitForSocket(m_sock, 20);
        }
    }
    while (libssh2_channel_close(ch) == LIBSSH2_ERROR_EAGAIN && t.elapsed() < timeoutMs + 2000)
        waitForSocket(m_sock, 20);
    while (libssh2_channel_free(ch) == LIBSSH2_ERROR_EAGAIN && t.elapsed() < timeoutMs + 3000)
        waitForSocket(m_sock, 20);
    return QString::fromUtf8(out).trimmed();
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
        if (n < 0) {
            noteLostConnection();
            return false;
        }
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
    if (m_session && !m_lost) {
        libssh2_session_set_blocking(m_session, 1);
        libssh2_channel_close(m_shell);
    }
    libssh2_channel_free(m_shell);
    m_shell = nullptr;
}

RemoteStat SshManager::stat(const QString &path)
{
    RemoteStat st;
    if (!m_sftp) {
        m_lastError = QStringLiteral("Not connected");
        return st;
    }
    LIBSSH2_SFTP_ATTRIBUTES attrs{};
    const QByteArray p = path.toUtf8();
    if (libssh2_sftp_stat_ex(m_sftp, p.constData(), unsigned(p.size()), LIBSSH2_SFTP_STAT, &attrs) != 0) {
        setSftpError(QStringLiteral("stat %1").arg(path));
        if (libssh2_session_last_errno(m_session) == LIBSSH2_ERROR_SFTP_PROTOCOL
            && libssh2_sftp_last_error(m_sftp) == LIBSSH2_FX_NO_SUCH_FILE)
            st.notFound = true;
        return st;
    }
    st.ok = true;
    st.size = (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE) ? qint64(attrs.filesize) : -1;
    st.mtimeMs = (attrs.flags & LIBSSH2_SFTP_ATTR_ACMODTIME) ? qint64(attrs.mtime) * 1000 : 0;
    return st;
}

bool SshManager::rename(const QString &from, const QString &to)
{
    if (!m_sftp) {
        m_lastError = QStringLiteral("No active SFTP connection");
        return false;
    }
    const QByteArray a = from.toUtf8(), b = to.toUtf8();
    // Без флага перезаписи: существующий файл не затираем (сервер вернёт ошибку)
    if (libssh2_sftp_rename_ex(m_sftp, a.constData(), unsigned(a.size()), b.constData(), unsigned(b.size()),
                               LIBSSH2_SFTP_RENAME_ATOMIC | LIBSSH2_SFTP_RENAME_NATIVE) != 0) {
        setSftpError(QStringLiteral("Failed to rename %1").arg(from));
        return false;
    }
    return true;
}
