#pragma once

#include <QString>
#include <QVector>
#include <functional>

class QWidget;
class ToolHost;
class ToolView;

struct ToolInfo {
    enum Placement { Tab, Bottom, Side }; // Side — вкладка правой панели (рядом с Claude)

    QString id;                 // "command", "git", "terminal", ...
    const char *titleKey;       // ключ для перевода (контекст "Tools")
    Placement placement = Tab;
    QString shortcut;           // например "Ctrl+Shift+G"; пусто — без горячей клавиши
    bool multi = false;         // можно открыть несколько экземпляров (терминалы)
    std::function<ToolView *(ToolHost *, QWidget *)> create;

    QString title() const;      // переведённый
};

// Единая точка регистрации инструментов — как BackendRegistry/ViewerRegistry.
class ToolRegistry
{
public:
    static ToolRegistry &instance();
    void registerTool(const ToolInfo &info);
    const QVector<ToolInfo> &all() const { return m_tools; }
    const ToolInfo *find(const QString &id) const;

private:
    QVector<ToolInfo> m_tools;
};
