#pragma once

#include <QCoreApplication>
#include <QString>
#include <QVector>
#include <functional>
#include "filebackend.h"

// Метаданные одного зарегистрированного типа подключения.
struct BackendTypeInfo {
    QString id;           // "local", "ssh", "ftp", в будущем "s3", "git", ...
    QString displayName;  // видимое пользователю имя (английский исходник: регистрация идёт до выбора языка)
    // Имя на текущем языке интерфейса
    QString title() const { return QCoreApplication::translate("QObject", displayName.toUtf8().constData()); }
    std::function<FileBackend *()> create; // фабрика — создаёт НЕ подключённый экземпляр
};

// Единая точка регистрации всех типов подключений. UI (ProfileEditorDialog,
// ConnectionManager) берёт список типов отсюда, а не хардкодит его —
// добавление нового коннектора не требует правки этих файлов, только:
//   1) новый класс, наследующий FileBackend;
//   2) одна строка регистрации в registerBuiltinBackends() (см. main.cpp).
//
// Единственное место, которое ВСЁ ЕЩЁ нужно руками дополнить под новый тип —
// страница полей формы в ProfileEditorDialog (см. комментарий там): общий
// набор полей ConnectionProfile (host/port/user/password/keyPath/remoteDir)
// покрывает большинство типовых подключений, но конкретные поля ввода в
// диалоге пока не генерируются автоматически.
class BackendRegistry
{
public:
    static BackendRegistry &instance();

    void registerType(const QString &id, const QString &displayName,
                       std::function<FileBackend *()> factory);

    QVector<BackendTypeInfo> allTypes() const { return m_types; }
    const BackendTypeInfo *find(const QString &id) const;

    // Создаёт бэкенд нужного типа И сразу подключает его через профиль.
    // Возвращает nullptr, если тип не зарегистрирован, либо неподключённый-
    // но-уже-удалённый объект при неудачном подключении (в обоих случаях
    // errorOut получает текст ошибки).
    FileBackend *createAndConnect(const ConnectionProfile &profile, QString *errorOut = nullptr) const;
    // То же с этапами подключения и флагом отмены (для ConnectTask)
    FileBackend *createAndConnect(const ConnectionProfile &profile, QString *errorOut,
                                  FileBackend::StageCallback stage,
                                  std::shared_ptr<std::atomic_bool> cancel) const;

private:
    QVector<BackendTypeInfo> m_types;
};
