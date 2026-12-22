#pragma once

#include "documentview.h"
#include "theme.h"
#include "connectionprofile.h"

class BackendWorker;

// То, что инструмент может узнать о приложении. Реализует MainWindow.
class ToolHost
{
public:
    virtual ~ToolHost() = default;
    // Собственное подключение для инструментов (создаётся лениво, по
    // профилю текущего подключения). nullptr — подключения нет.
    virtual BackendWorker *toolConnection() = 0;
    virtual ConnectionProfile currentProfile() const = 0;
    virtual QString currentRoot() const = 0;       // корень дерева файлов
    virtual QString currentDirectory() const = 0;  // папка открытого файла, иначе корень
    virtual const Theme &currentTheme() const = 0;
    virtual void openFileAt(const QString &path, int line) = 0; // открыть во вкладке (line ≤ 0 — без перехода)
    // Инструмент поменял файлы на диске (git pull, checkout, discard): обновить дерево и вкладки
    virtual void workingTreeChanged() {}
};

// Вкладка-инструмент: не привязана к файлу (displayPath пуст), живёт в
// панели со вкладками или в нижней панели. Находится по toolId().
//
// Чтобы добавить инструмент: наследуйте ToolView и зарегистрируйте его в
// ToolRegistry (см. registerBuiltinTools() в main.cpp).
class ToolView : public DocumentView
{
    Q_OBJECT
public:
    explicit ToolView(QWidget *parent = nullptr) : DocumentView(parent) {}

    virtual QString toolId() const = 0;
    virtual QString toolTitle() const = 0;            // уже переведённый
    virtual void applyTheme(const Theme &) {}
    // Масштаб области, где лежит инструмент (1.0 — как есть). Обычный текст
    // наследует шрифт области сам; переопределять нужно только там, где шрифт
    // задан явно (терминал, diff).
    virtual void applyZoom(double) {}
    // Подключение сменилось/оборвалось: инструмент должен забыть старый worker.
    virtual void connectionReset() {}
    // Основное подключение переподключилось к тому же серверу после обрыва.
    // По умолчанию — как смена подключения; у SSH-терминала своё соединение.
    virtual void connectionRestored() { connectionReset(); }

    bool loadFromBackend(FileBackend *, const QString &, qint64) override { return true; }
};
