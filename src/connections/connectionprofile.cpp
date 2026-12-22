#include "connectionprofile.h"
#include <QCoreApplication>

#include <QSettings>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QFile>
#include <QUrl>
#include <QUuid>
#include <QSet>
#include "secretstore.h"

static QString secretKey(const QString &id) { return QStringLiteral("conn/") + id; }

QVector<ConnectionProfile> ConnectionStore::loadAll()
{
    QVector<ConnectionProfile> result;
    QSettings settings;
    bool needRewrite = false; // были профили без id или с открытым паролем

    int count = settings.beginReadArray("connections");
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        ConnectionProfile p;
        p.id = settings.value("id").toString();
        if (p.id.isEmpty()) {
            p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            needRewrite = true;
        }
        p.name = settings.value("name").toString();

        // Профили, сохранённые до этого рефакторинга, хранили тип как число
        // (0=Local, 1=Ssh, 2=Ftp) — старый enum. Новый формат хранит строковый
        // id ("local"/"ssh"/"ftp"). Отличаем: если значение читается как чисто
        // цифровая строка — это старый формат, конвертируем; иначе берём как есть.
        QString rawType = settings.value("type", "ssh").toString();
        bool isNumeric = false;
        int legacyVal = rawType.toInt(&isNumeric);
        if (isNumeric) {
            switch (legacyVal) {
            case 0: p.type = "local"; break;
            case 1: p.type = "ssh"; break;
            case 2: p.type = "ftp"; break;
            default: p.type = "ssh"; break;
            }
        } else {
            p.type = rawType;
        }
        p.host = settings.value("host").toString();
        p.port = settings.value("port", 22).toInt();
        p.user = settings.value("user").toString();
        const QString plain = settings.value("password").toString();
        bool found = false;
        const QString secret = SecretStore::isAvailable() ? SecretStore::get(secretKey(p.id), &found) : QString();
        if (found)
            p.password = secret;
        else
            p.password = plain;
        if (!plain.isEmpty() && SecretStore::isAvailable())
            needRewrite = true; // перенести из открытого текста в хранилище
        p.keyPath = settings.value("keyPath").toString();
        p.remoteDir = settings.value("remoteDir").toString();
        result.push_back(p);
    }
    settings.endArray();

    if (needRewrite)
        saveAll(result);
    return result;
}

void ConnectionStore::saveAll(const QVector<ConnectionProfile> &input)
{
    QVector<ConnectionProfile> profiles = input;
    for (auto &p : profiles) {
        if (p.id.isEmpty())
            p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }

    QSettings settings;

    // Секреты удалённых профилей не оставляем в хранилище
    QSet<QString> keep;
    for (const auto &p : profiles)
        keep.insert(p.id);
    if (SecretStore::isAvailable()) {
        const int old = settings.beginReadArray("connections");
        for (int i = 0; i < old; ++i) {
            settings.setArrayIndex(i);
            const QString oldId = settings.value("id").toString();
            if (!oldId.isEmpty() && !keep.contains(oldId))
                SecretStore::remove(secretKey(oldId));
        }
        settings.endArray();
    }

    settings.remove("connections"); // чтобы не оставались хвосты старых записей (в т.ч. пароли)
    settings.beginWriteArray("connections");
    for (int i = 0; i < profiles.size(); ++i) {
        settings.setArrayIndex(i);
        const ConnectionProfile &p = profiles[i];
        settings.setValue("id", p.id);
        settings.setValue("name", p.name);
        settings.setValue("type", p.type);
        settings.setValue("host", p.host);
        settings.setValue("port", p.port);
        settings.setValue("user", p.user);
        // Пароль — в хранилище; в QSettings только если хранилище недоступно
        // или запись не удалась.
        if (!p.password.isEmpty()) {
            if (!(SecretStore::isAvailable() && SecretStore::set(secretKey(p.id), p.password)))
                settings.setValue("password", p.password);
        } else if (SecretStore::isAvailable()) {
            SecretStore::remove(secretKey(p.id));
        }
        settings.setValue("keyPath", p.keyPath);
        settings.setValue("remoteDir", p.remoteDir);
    }
    settings.endArray();
}

QVector<ConnectionProfile> ConnectionStore::importFromFileZillaXml(const QString &filePath, QString *errorOut)
{
    QVector<ConnectionProfile> result;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errorOut) *errorOut = QCoreApplication::translate("Connections", "Cannot open file %1").arg(filePath);
        return result;
    }

    QXmlStreamReader xml(&file);

    ConnectionProfile current;
    bool inServer = false;
    QString currentElement;
    QString passEncoding;

    while (!xml.atEnd() && !xml.hasError()) {
        QXmlStreamReader::TokenType token = xml.readNext();

        if (token == QXmlStreamReader::StartElement) {
            currentElement = xml.name().toString();
            if (currentElement == "Server") {
                inServer = true;
                current = ConnectionProfile();
                current.port = 21;
            } else if (inServer && currentElement == "Pass") {
                passEncoding = xml.attributes().value("encoding").toString();
            }
        } else if (token == QXmlStreamReader::Characters && inServer && !xml.isWhitespace()) {
            const QString text = xml.text().toString();
            if (currentElement == "Host") {
                current.host = text;
            } else if (currentElement == "Port") {
                current.port = text.toInt();
            } else if (currentElement == "Protocol") {
                // FileZilla: 0 = FTP, 1 = SFTP, 3/4 = FTPS/FTPES (TLS не поддерживаем — импортируем как FTP)
                int proto = text.toInt();
                current.type = (proto == 1) ? "ssh" : "ftp";
            } else if (currentElement == "User") {
                current.user = text;
            } else if (currentElement == "Pass") {
                current.password = (passEncoding == "base64")
                ? QString::fromUtf8(QByteArray::fromBase64(text.toUtf8()))
                : text;
            } else if (currentElement == "Name") {
                current.name = text;
            } else if (currentElement == "RemoteDir" || currentElement == "RemotePath") {
                current.remoteDir = text;
            }
        } else if (token == QXmlStreamReader::EndElement) {
            if (xml.name().toString() == QStringLiteral("Server") && inServer) {
                if (current.remoteDir.isEmpty())
                    current.remoteDir = "/";
                if (current.name.isEmpty())
                    current.name = QStringLiteral("%1@%2").arg(current.user, current.host);
                result.push_back(current);
                inServer = false;
            }
        }
    }

    if (xml.hasError()) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Connections", "XML error: %1 (line %2)")
                            .arg(xml.errorString()).arg(xml.lineNumber());
        return QVector<ConnectionProfile>();
    }

    if (result.isEmpty() && errorOut)
        *errorOut = QCoreApplication::translate("Connections", "No connections (<Server>...</Server>) were found in the file");

    return result;
}

QVector<ConnectionProfile> ConnectionStore::importFromPuttyRegistry(QString *errorOut)
{
    QVector<ConnectionProfile> result;
#ifdef _WIN32
    QSettings reg("HKEY_CURRENT_USER\\Software\\SimonTatham\\PuTTY\\Sessions", QSettings::NativeFormat);
    const QStringList sessionKeys = reg.childGroups();

    if (sessionKeys.isEmpty()) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Connections", "No saved PuTTY sessions were found in the registry.");
        return result;
    }

    for (const QString &encodedName : sessionKeys) {
        reg.beginGroup(encodedName);

        ConnectionProfile p;
        // PuTTY кодирует спецсимволы в имени сессии через %XX (тот же
        // принцип, что и URL-encoding) — декодируем так же.
        p.name = QString::fromUtf8(QByteArray::fromPercentEncoding(encodedName.toUtf8()));
        p.type = "ssh";
        p.host = reg.value("HostName").toString();
        p.port = reg.value("PortNumber", 22).toInt();
        p.user = reg.value("UserName").toString();
        p.keyPath = reg.value("PublicKeyFile").toString();
        p.remoteDir = "/";
        // Пароль не читаем — PuTTY принципиально не хранит его в реестре.

        reg.endGroup();

        if (!p.host.isEmpty())
            result.push_back(p);
    }
#else
    if (errorOut)
        *errorOut = QCoreApplication::translate("Connections", "Import from PuTTY is only available on Windows (PuTTY keeps its sessions in the registry).");
#endif
    return result;
}

bool ConnectionStore::exportToFileZillaXml(const QVector<ConnectionProfile> &profiles,
                                           const QString &filePath, QString *errorOut)
{
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Connections", "Cannot create file %1").arg(filePath);
        return false;
    }

    QXmlStreamWriter xml(&file);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement("FileZilla3");
    xml.writeAttribute("version", "3.67.1");
    xml.writeAttribute("platform", "windows");
    xml.writeStartElement("Servers");

    int exported = 0;
    for (const auto &p : profiles) {
        if (p.type == "local")
            continue; // локальные папки в FileZilla экспортировать некуда
        if (p.type != "ssh" && p.type != "ftp")
            continue; // неизвестные будущие типы (s3, git...) в FileZilla тоже некуда положить

        xml.writeStartElement("Server");
        xml.writeTextElement("Host", p.host);
        xml.writeTextElement("Port", QString::number(p.port));
        xml.writeTextElement("Protocol", p.type == "ssh" ? "1" : "0");
        xml.writeTextElement("Type", "0");
        xml.writeTextElement("User", p.user);

        xml.writeStartElement("Pass");
        xml.writeAttribute("encoding", "base64");
        xml.writeCharacters(QString::fromUtf8(p.password.toUtf8().toBase64()));
        xml.writeEndElement(); // Pass

        xml.writeTextElement("Logontype", "1");
        xml.writeTextElement("PasvMode", "MODE_DEFAULT");
        xml.writeTextElement("EncodingType", "Auto");
        xml.writeTextElement("BypassProxy", "0");
        xml.writeTextElement("Name", p.name);
        xml.writeTextElement("SyncBrowsing", "0");
        xml.writeTextElement("DirectoryComparison", "0");
        xml.writeEndElement(); // Server

        ++exported;
    }

    xml.writeEndElement(); // Servers
    xml.writeEndElement(); // FileZilla3
    xml.writeEndDocument();
    file.close();

    if (exported == 0 && errorOut)
        *errorOut = QCoreApplication::translate("Connections", "There are no connections to export (Local Folder profiles are not exported to FileZilla).");

    return exported > 0;
}

bool ConnectionStore::exportToPuttyRegistry(const QVector<ConnectionProfile> &profiles, QString *errorOut)
{
#ifdef _WIN32
    QSettings reg("HKEY_CURRENT_USER\\Software\\SimonTatham\\PuTTY\\Sessions", QSettings::NativeFormat);

    int exported = 0;
    for (const auto &p : profiles) {
        if (p.type != "ssh")
            continue; // PuTTY понимает SSH/Telnet — FTP, Local и прочие сюда не пишем

        QString encodedName = QString::fromUtf8(QUrl::toPercentEncoding(p.name));
        reg.beginGroup(encodedName);
        reg.setValue("HostName", p.host);
        reg.setValue("PortNumber", p.port);
        reg.setValue("UserName", p.user);
        reg.setValue("Protocol", "ssh");
        if (!p.keyPath.isEmpty())
            reg.setValue("PublicKeyFile", p.keyPath);
        reg.endGroup();
        ++exported;
    }
    reg.sync();

    if (exported == 0 && errorOut)
        *errorOut = QCoreApplication::translate("Connections", "There are no SSH connections to export to PuTTY (FTP and Local profiles are skipped).");

    return exported > 0;
#else
    if (errorOut)
        *errorOut = QCoreApplication::translate("Connections", "Export to PuTTY is only available on Windows.");
    return false;
#endif
}
