#include "ftpbackend.h"

#include <QTcpSocket>
#include <QCoreApplication>
#include <QThread>
#include <QFile>
#include <QRegularExpression>

FtpBackend::~FtpBackend()
{
    disconnectBackend();
}

int FtpBackend::readResponse(QString *responseText)
{
    if (!m_control)
        return 0;

    QByteArray all;
    QString firstCode;
    while (true) {
        if (!m_control->canReadLine()) {
            if (!m_control->waitForReadyRead(15000))
                return 0; // таймаут
            continue;
        }
        QByteArray line = m_control->readLine();
        all += line;
        QString lineStr = QString::fromUtf8(line).trimmed();
        if (lineStr.size() < 4)
            continue;
        QString code = lineStr.left(3);
        QChar sep = lineStr[3];
        if (firstCode.isEmpty())
            firstCode = code;
        if (sep == ' ' && code == firstCode)
            break; // последняя строка (возможно, многострочного) ответа
    }

    if (responseText)
        *responseText = QString::fromUtf8(all);
    return firstCode.toInt();
}

int FtpBackend::sendCommand(const QString &cmd, QString *responseText)
{
    if (!m_control || m_control->state() != QAbstractSocket::ConnectedState) {
        m_lastError = "Нет активного FTP-соединения";
        return 0;
    }
    m_control->write(cmd.toUtf8() + "\r\n");
    if (!m_control->waitForBytesWritten(15000)) {
        m_lastError = "Таймаут отправки команды FTP";
        return 0;
    }
    int code = readResponse(responseText);
    if (code == 0)
        m_lastError = "Таймаут ответа FTP-сервера";
    return code;
}

bool FtpBackend::connectToHost(const QString &host, int port, const QString &user, const QString &password)
{
    disconnectBackend();

    reportStage(QCoreApplication::translate("Connect", "Connecting to %1:%2\u2026").arg(host).arg(port));
    m_control = new QTcpSocket();
    m_control->connectToHost(host, port);
    // Ждём кусками, чтобы видеть отмену
    bool connected = false;
    for (int waited = 0; waited < 15000 && !connectCancelled(); waited += 250) {
        if (m_control->waitForConnected(250)) {
            connected = true;
            break;
        }
        if (m_control->state() == QAbstractSocket::UnconnectedState)
            break; // отказ сразу (порт закрыт, хост не найден)
    }
    if (!connected) {
        m_lastError = connectCancelled() ? QStringLiteral("Cancelled")
                                         : QStringLiteral("Не удалось подключиться к %1:%2: %3").arg(host).arg(port).arg(m_control->errorString());
        delete m_control;
        m_control = nullptr;
        return false;
    }

    QString resp;
    int code = readResponse(&resp); // приветственный баннер, обычно 220
    if (code != 220) {
        m_lastError = QStringLiteral("FTP-сервер не поприветствовал: %1").arg(resp);
        disconnectBackend();
        return false;
    }

    reportStage(QCoreApplication::translate("Connect", "Signing in as %1\u2026").arg(user));
    code = sendCommand("USER " + user, &resp);
    if (code == 331) {
        code = sendCommand("PASS " + password, &resp);
        if (code != 230) {
            m_lastError = QStringLiteral("Ошибка аутентификации: %1").arg(resp);
            disconnectBackend();
            return false;
        }
    } else if (code != 230) {
        m_lastError = QStringLiteral("Ошибка USER: %1").arg(resp);
        disconnectBackend();
        return false;
    }

    code = sendCommand("TYPE I", &resp); // двоичный режим передачи
    if (code != 200) {
        m_lastError = QStringLiteral("Не удалось переключиться в двоичный режим: %1").arg(resp);
        disconnectBackend();
        return false;
    }

    m_connected = true;
    return true;
}

void FtpBackend::moveToThreadHook(QThread *t)
{
    if (m_control)
        m_control->moveToThread(t);
}

void FtpBackend::disconnectBackend()
{
    if (m_control) {
        if (m_control->state() == QAbstractSocket::ConnectedState) {
            m_control->write("QUIT\r\n");
            m_control->waitForBytesWritten(2000);
        }
        m_control->close();
        delete m_control;
        m_control = nullptr;
    }
    m_connected = false;
}

QTcpSocket *FtpBackend::openPassiveDataConnection()
{
    QString resp;
    int code = sendCommand("PASV", &resp);
    if (code != 227) {
        m_lastError = QStringLiteral("PASV не удалась: %1").arg(resp);
        return nullptr;
    }

    static const QRegularExpression re("\\((\\d+),(\\d+),(\\d+),(\\d+),(\\d+),(\\d+)\\)");
    auto m = re.match(resp);
    if (!m.hasMatch()) {
        m_lastError = "Не удалось разобрать ответ PASV: " + resp;
        return nullptr;
    }

    QString ip = QString("%1.%2.%3.%4").arg(m.captured(1), m.captured(2), m.captured(3), m.captured(4));
    int port = m.captured(5).toInt() * 256 + m.captured(6).toInt();

    auto *data = new QTcpSocket();
    data->connectToHost(ip, port);
    if (!data->waitForConnected(15000)) {
        m_lastError = QStringLiteral("Не удалось открыть data-соединение %1:%2").arg(ip).arg(port);
        delete data;
        return nullptr;
    }
    return data;
}

QVector<FileEntry> FtpBackend::parseUnixListing(const QByteArray &listing) const
{
    QVector<FileEntry> result;
    // Пример строки: "drwxr-xr-x  2 user group  4096 Jan 01 00:00 dirname"
    static const QRegularExpression re(
        "^([-dlpscb])[-rwxXsStT]{9}\\+?\\s+\\d+\\s+\\S+\\s+\\S+\\s+(\\d+)\\s+\\S+\\s+\\S+\\s+\\S+\\s+(.+)$");

    const QStringList lines = QString::fromUtf8(listing).split('\n', Qt::SkipEmptyParts);
    for (QString line : lines) {
        line.remove('\r');
        if (line.isEmpty() || line.startsWith("total "))
            continue;

        auto m = re.match(line);
        if (!m.hasMatch())
            continue;

        QString name = m.captured(3).trimmed();
        if (name.isEmpty() || name == "." || name == "..")
            continue;
        int arrow = name.indexOf(" -> "); // симлинк вида "name -> target"
        if (arrow >= 0)
            name = name.left(arrow);

        FileEntry fe;
        fe.name = name;
        fe.isDir = (m.captured(1) == "d");
        fe.size = m.captured(2).toLongLong();
        result.push_back(fe);
    }
    return result;
}

bool FtpBackend::listDir(const QString &path, QVector<FileEntry> &out)
{
    out.clear();
    QTcpSocket *data = openPassiveDataConnection();
    if (!data)
        return false;

    QString resp;
    int code = sendCommand("LIST " + path, &resp);
    if (code != 150 && code != 125) {
        m_lastError = QStringLiteral("LIST не удалась: %1").arg(resp);
        delete data;
        return false;
    }

    QByteArray listing;
    while (data->state() != QAbstractSocket::UnconnectedState) {
        if (!data->waitForReadyRead(3000)) {
            if (data->state() != QAbstractSocket::ConnectedState)
                break;
            continue;
        }
        listing += data->readAll();
    }
    listing += data->readAll();
    delete data;

    readResponse(); // 226 Transfer complete

    out = parseUnixListing(listing);
    return true;
}

bool FtpBackend::downloadFile(const QString &remotePath, const QString &localPath,
                               const ProgressCallback &onProgress, const CancelCallback &onCancelRequested)
{
    QTcpSocket *data = openPassiveDataConnection();
    if (!data)
        return false;

    QString resp;
    int code = sendCommand("RETR " + remotePath, &resp);
    if (code != 150 && code != 125) {
        m_lastError = QStringLiteral("RETR не удалась: %1").arg(resp);
        delete data;
        return false;
    }

    QFile local(localPath);
    if (!local.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_lastError = QStringLiteral("Не удалось создать локальный файл %1").arg(localPath);
        data->abort();
        delete data;
        return false;
    }

    qint64 totalDone = 0;
    bool ok = true;
    bool cancelled = false;
    while (data->state() != QAbstractSocket::UnconnectedState) {
        if (!data->waitForReadyRead(3000)) {
            if (data->state() != QAbstractSocket::ConnectedState)
                break;
        } else {
            QByteArray chunk = data->readAll();
            if (local.write(chunk) != chunk.size()) {
                ok = false;
                m_lastError = "Не удалось записать на локальный диск";
                break;
            }
            totalDone += chunk.size();
            if (onProgress)
                onProgress(totalDone);
        }
        if (onCancelRequested && onCancelRequested()) {
            cancelled = true;
            ok = false;
            m_lastError = "Отменено пользователем";
            break;
        }
    }
    if (ok) {
        QByteArray rest = data->readAll();
        if (!rest.isEmpty())
            local.write(rest);
    }

    local.close();
    if (data->state() != QAbstractSocket::UnconnectedState)
        data->abort();
    delete data;

    if (cancelled)
        sendCommand("ABOR");
    else
        readResponse(); // 226 Transfer complete

    if (!ok)
        QFile::remove(localPath);

    return ok;
}

bool FtpBackend::uploadFile(const QString &localPath, const QString &remotePath,
                             const ProgressCallback &onProgress, const CancelCallback &onCancelRequested)
{
    QFile local(localPath);
    if (!local.open(QIODevice::ReadOnly)) {
        m_lastError = QStringLiteral("Не удалось открыть локальный файл %1").arg(localPath);
        return false;
    }

    QTcpSocket *data = openPassiveDataConnection();
    if (!data)
        return false;

    QString resp;
    int code = sendCommand("STOR " + remotePath, &resp);
    if (code != 150 && code != 125) {
        m_lastError = QStringLiteral("STOR не удалась: %1").arg(resp);
        delete data;
        return false;
    }

    qint64 totalDone = 0;
    bool ok = true;
    bool cancelled = false;
    while (!local.atEnd()) {
        QByteArray chunk = local.read(1 << 20);
        qint64 written = data->write(chunk);
        if (written != chunk.size() || !data->waitForBytesWritten(15000)) {
            ok = false;
            m_lastError = "Ошибка записи в data-соединение";
            break;
        }
        totalDone += chunk.size();
        if (onProgress)
            onProgress(totalDone);
        if (onCancelRequested && onCancelRequested()) {
            cancelled = true;
            ok = false;
            m_lastError = "Отменено пользователем";
            break;
        }
    }

    data->disconnectFromHost();
    if (data->state() != QAbstractSocket::UnconnectedState)
        data->waitForDisconnected(3000);
    delete data;

    if (cancelled)
        sendCommand("ABOR");
    else
        readResponse(); // 226 Transfer complete

    return ok;
}

bool FtpBackend::createEmptyFile(const QString &path)
{
    QTcpSocket *data = openPassiveDataConnection();
    if (!data)
        return false;

    QString resp;
    int code = sendCommand("STOR " + path, &resp);
    if (code != 150 && code != 125) {
        m_lastError = QStringLiteral("Не удалось создать файл: %1").arg(resp);
        delete data;
        return false;
    }

    data->disconnectFromHost();
    if (data->state() != QAbstractSocket::UnconnectedState)
        data->waitForDisconnected(3000);
    delete data;

    readResponse();
    return true;
}

bool FtpBackend::removeFile(const QString &path)
{
    QString resp;
    int code = sendCommand("DELE " + path, &resp);
    if (code != 250) {
        m_lastError = QStringLiteral("Не удалось удалить файл: %1").arg(resp);
        return false;
    }
    return true;
}

bool FtpBackend::createDir(const QString &path)
{
    QString resp;
    int code = sendCommand("MKD " + path, &resp);
    if (code != 257) {
        m_lastError = QStringLiteral("Не удалось создать папку: %1").arg(resp);
        return false;
    }
    return true;
}

bool FtpBackend::removeDirRecursive(const QString &path)
{
    QVector<FileEntry> entries;
    if (!listDir(path, entries))
        return false;

    for (const auto &e : entries) {
        QString childPath = path;
        if (!childPath.endsWith('/'))
            childPath += '/';
        childPath += e.name;

        if (e.isDir) {
            if (!removeDirRecursive(childPath))
                return false;
        } else {
            if (!removeFile(childPath))
                return false;
        }
    }

    QString resp;
    int code = sendCommand("RMD " + path, &resp);
    if (code != 250) {
        m_lastError = QStringLiteral("Не удалось удалить папку: %1").arg(resp);
        return false;
    }
    return true;
}

bool FtpBackend::isConnected() const
{
    return m_connected && m_control && m_control->state() == QAbstractSocket::ConnectedState;
}

bool FtpBackend::keepAlive()
{
    if (!isConnected())
        return false;
    if (sendCommand(QStringLiteral("NOOP")) == 0)
        m_connected = false; // нет ответа — соединение потеряно
    return isConnected();
}

bool FtpBackend::rename(const QString &from, const QString &to)
{
    QString resp;
    if (sendCommand("RNFR " + from, &resp) != 350) {
        m_lastError = QStringLiteral("Rename failed: %1").arg(resp.trimmed());
        return false;
    }
    if (sendCommand("RNTO " + to, &resp) != 250) {
        m_lastError = QStringLiteral("Rename failed: %1").arg(resp.trimmed());
        return false;
    }
    return true;
}
