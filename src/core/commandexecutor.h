#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// Результат запуска программы (см. CommandExecutor::exec).
struct ExecResult {
    int exitCode = -1;
    QByteArray out;
    QByteArray err;
    bool truncated = false; // вывод длиннее лимита — остаток отброшен
};

// Возможность "запустить программу там, где живёт подключение": обычный
// процесс для локальной папки, exec-канал для SSH. Нужна git-у и другим
// инструментам. Бэкенд, умеющий это, наследует и FileBackend, и
// CommandExecutor; получить интерфейс из FileBackend* — executorOf().
class CommandExecutor
{
public:
    virtual ~CommandExecutor() = default;

    // Синхронный (блокирующий) запуск. false — не удалось запустить или
    // таймаут (причина — в execError()); код возврата программы — в
    // result.exitCode. Вызывать НЕ из потока UI: см. BackendWorker.
    virtual bool exec(const QString &workDir, const QString &program, const QStringList &args,
                      ExecResult &result, qint64 maxBytes = 8 * 1024 * 1024) = 0;
    virtual QString execError() const = 0;
};

class FileBackend;
// nullptr — если этот тип подключения не умеет запускать команды (FTP).
CommandExecutor *executorOf(FileBackend *backend);
