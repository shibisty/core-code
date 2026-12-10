#pragma once

#include <QString>

// Безопасное хранилище секретов (пароли подключений, ключи API).
// Windows: Диспетчер учётных данных (Credential Manager) — шифруется
// учётной записью пользователя. Другие ОС: QtKeychain, если приложение
// собрано с ним (HAVE_QTKEYCHAIN), иначе хранилище недоступно.
class SecretStore
{
public:
    static bool isAvailable();
    static QString backendName();

    // Пустое значение удаляет запись. false — не удалось записать.
    static bool set(const QString &key, const QString &value);
    // found (если не nullptr) — была ли запись.
    static QString get(const QString &key, bool *found = nullptr);
    static bool remove(const QString &key);
};
