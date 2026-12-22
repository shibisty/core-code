#pragma once

#include <QWidget>
#include "filebackend.h"

// Базовый класс содержимого одной вкладки — текстовый редактор, просмотр
// изображений, hex-просмотр и (в будущем) что угодно ещё: терминал,
// сравнение файлов, просмотр PDF и т.д.
//
// Чтобы добавить новый тип "окна":
//   1. Наследуйте DocumentView, реализуйте как минимум loadFromBackend().
//   2. Зарегистрируйте фабрику в ViewerRegistry (documents/viewerregistry.h)
//      под нужными расширениями файлов — см. registerBuiltinViewers() в
//      main.cpp.
// MainWindow дальше работает с вашим классом полностью через этот общий
// интерфейс, никаких дополнительных правок в MainWindow не требуется.
class DocumentView : public QWidget
{
    Q_OBJECT
public:
    explicit DocumentView(QWidget *parent = nullptr) : QWidget(parent) {}
    ~DocumentView() override = default;

    // Загружает содержимое файла с бэкенда. path — путь на бэкенде,
    // sizeHint — размер в байтах, если известен заранее (иначе -1).
    // При неудаче сам показывает пользователю сообщение об ошибке (через
    // QMessageBox с parent = this) и возвращает false — MainWindow в этом
    // случае просто не создаёт вкладку.
    virtual bool loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint) = 0;

    // Сохраняет изменения обратно на бэкенд. Для read-only просмотрщиков
    // (картинки, hex) можно не переопределять — по умолчанию no-op, а
    // canSave() должен вернуть false, чтобы пункт меню "Сохранить" был
    // задизейблен для таких вкладок.
    virtual bool saveToBackend(FileBackend *backend, const QString &path)
    {
        Q_UNUSED(backend);
        Q_UNUSED(path);
        return false;
    }
    virtual bool canSave() const { return false; }
    virtual bool isDirty() const { return false; }

    QString displayPath() const { return m_path; }

    // Каким файл был на сервере при открытии или последнем сохранении:
    // по нему замечаем, что его изменили снаружи (git pull, коллега, скрипт, ИИ)
    RemoteStat remoteStamp() const { return m_remoteStamp; }
    void setRemoteStamp(const RemoteStat &st) { m_remoteStamp = st; m_notifiedStamp = RemoteStat(); }
    // Изменение, о котором уже сказали (чтобы не повторять каждые 5 секунд)
    RemoteStat notifiedStamp() const { return m_notifiedStamp; }
    void setNotifiedStamp(const RemoteStat &st) { m_notifiedStamp = st; }
    // Перечитать с сервера (вкладка уже открыта); по умолчанию — как при открытии
    virtual bool reloadFromBackend(FileBackend *backend) { return loadFromBackend(backend, m_path, -1); }
    void setDisplayPath(const QString &path) { m_path = path; } // используется при "Сохранить как"

    // Короткие строки для статус-бара; пустая строка = скрыть
    // соответствующий раздел (например, у картинки нет позиции курсора).
    virtual QString statusSummary() const { return QString(); }   // "Length: 3050  Lines: 128" / "1024×768 PNG"
    virtual QString cursorSummary() const { return QString(); }   // "Ln: 1  Col: 1  Pos: 0"
    virtual QString eolSummary() const { return QString(); }      // "UTF-8 / LF"

    virtual bool supportsEolMenu() const { return false; }
    virtual void showEolMenu() {}

signals:
    void dirtyChanged(bool dirty);
    void statusChanged(); // просим MainWindow перечитать *Summary()

protected:
    QString m_path;
    RemoteStat m_remoteStamp;
    RemoteStat m_notifiedStamp;
};
