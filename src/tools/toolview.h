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
    // Подключение сменилось/оборвалось: инструмент должен забыть старый worker.
    virtual void connectionReset() {}

    bool loadFromBackend(FileBackend *, const QString &, qint64) override { return true; }
};
