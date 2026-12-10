#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include "connectionprofile.h"

// Интерактивная оболочка. У каждой сессии СВОЁ подключение/процесс — с
// деревом файлов и другими инструментами она ничего не делит.
class ShellSession : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    virtual bool start(const QString &workDir, int cols, int rows) = 0;
    virtual void write(const QByteArray &data) = 0;
    virtual void resize(int cols, int rows) = 0;
    virtual void close() = 0;
    virtual QString errorString() const = 0;

signals:
    void dataReceived(const QByteArray &data);
    void finished(const QString &reason);
};

// Создаёт сессию для профиля: "ssh" — shell-канал с PTY. Локальные оболочки
// (cmd/PowerShell) запускает сам терминал через ConPTY. nullptr и текст в
// error — тип подключения не поддерживается.
ShellSession *createShellSession(const ConnectionProfile &profile, QObject *parent, QString *error);
