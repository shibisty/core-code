#pragma once

#include <QTabWidget>

class ToolView;

// Нижняя панель под рабочими областями: терминал, git, команды... Закрытие
// последней вкладки прячет панель (сигнал emptied()).
class BottomPanel : public QTabWidget
{
    Q_OBJECT
public:
    explicit BottomPanel(QWidget *parent = nullptr);

    void addToolTab(ToolView *view);
    ToolView *findTool(const QString &toolId) const;
    QList<ToolView *> tools() const;

signals:
    void emptied();
};
