#pragma once

#include <QString>
#include <QVector>

// Тип подключения теперь строковый id ("local", "ssh", "ftp", в будущем
// "s3", "git" и т.д.) вместо enum — так добавление нового типа подключения
// не требует правки этого файла, только регистрации в BackendRegistry.
struct ConnectionProfile {
    QString id;         // стабильный идентификатор (UUID); ключ секрета в SecretStore
    QString name;
    QString type = "ssh";

    QString host;
    int port = 22;
    QString user;
    QString password;
    QString keyPath;    // используется не всеми типами (например, SSH)
    QString remoteDir;  // для Local — это и есть путь к папке на диске
};

// Хранит список сохранённых профилей подключения в QSettings, чтобы не
// вводить данные заново при каждом запуске.
//
// Пароли хранятся не в QSettings, а в SecretStore (на Windows — Диспетчер
// учётных данных), ключ "conn/<id>". Если хранилище недоступно, пароль
// остаётся в QSettings открытым текстом (запасной вариант). Старые
// профили с открытым паролем переносятся в хранилище при первой загрузке.
class ConnectionStore
{
public:
    static QVector<ConnectionProfile> loadAll();
    static void saveAll(const QVector<ConnectionProfile> &profiles);

    // Разбирает экспорт списка сайтов из FileZilla — файл вида
    // <FileZilla3><Servers><Server>... Протокол FileZilla Protocol=1 (SFTP)
    // импортируется как "ssh", всё остальное (0=FTP, 3/4=FTPS/FTPES,
    // TLS мы не поддерживаем) — как "ftp".
    static QVector<ConnectionProfile> importFromFileZillaXml(const QString &filePath, QString *errorOut = nullptr);

    // Читает сохранённые сессии PuTTY из реестра Windows. Доступно только
    // на Windows. PuTTY принципиально не хранит пароли в реестре —
    // импортируются только хост/порт/логин/путь к приватному ключу.
    static QVector<ConnectionProfile> importFromPuttyRegistry(QString *errorOut = nullptr);

    // Экспортирует профили в формат FileZilla. Профили типа "local"
    // пропускаются (в FileZilla их некуда положить).
    static bool exportToFileZillaXml(const QVector<ConnectionProfile> &profiles,
                                      const QString &filePath, QString *errorOut = nullptr);

    // Пишет сессии в реестр PuTTY (только тип "ssh"). Доступно только на
    // Windows. Пароль не пишется — PuTTY его не хранит.
    static bool exportToPuttyRegistry(const QVector<ConnectionProfile> &profiles, QString *errorOut = nullptr);
};
