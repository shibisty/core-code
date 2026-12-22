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
    // Текущая папка оболочки, если её сообщил сам терминал (OSC 7) — для переподключения
    virtual void setWorkDir(const QString &) {}
    // Ждём следующей попытки переподключения — попробовать сейчас
    virtual void retryNow() {}

signals:
    void dataReceived(const QByteArray &data);
    void finished(const QString &reason); // сессия закончилась и сама не вернётся
    // Соединение оборвалось; сессия переподключается сама, пока её не закроют
    void connectionLost();
    void reconnectFailed(const QString &error, int retryInSec);
    void reconnected(const QString &workDir);
};

// Создаёт сессию для профиля: "ssh" — shell-канал с PTY. Локальные оболочки
// (cmd/PowerShell) запускает сам терминал через ConPTY. nullptr и текст в
// error — тип подключения не поддерживается.
ShellSession *createShellSession(const ConnectionProfile &profile, QObject *parent, QString *error);
