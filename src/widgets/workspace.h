#pragma once

#include <QColor>
#include <QList>
#include <QPointer>
#include <QString>
#include <QWidget>

class Pane;
class QSplitter;
class QTimer;

// Рабочая область: от одной до четырёх панелей (Pane), у каждой свои вкладки.
// Панели раскладываются как в Explorer: 1 — на всю область, 2 — рядом,
// 3–4 — две сверху и остальные снизу. Переключаются области плитками на
// панели внизу окна (WorkspaceDock).
class Workspace : public QWidget
{
    Q_OBJECT
public:
    static constexpr int kMaxPanes = 4;

    Workspace(const QString &name, const QColor &color, QWidget *parent = nullptr);

    QString name;
    QColor color;

    QList<Pane *> panes() const { return m_panes; }
    Pane *activePane() const;
    void setActivePane(Pane *pane);

    // Новая пустая панель; nullptr, если их уже четыре.
    Pane *addPane();
    // Вкладки закрываемой панели переезжают в соседнюю — ничего не теряется.
    // false, если панель последняя.
    bool closePane(Pane *pane);

    int tabCount() const;
    QString tooltipHtml() const;

    static QList<QColor> palette();

signals:
    void paneAdded(Pane *pane);       // чтобы MainWindow подключил сигналы вкладок
    void activePaneChanged(Pane *pane);
    void layoutChanged();             // число панелей или вкладок изменилось — плитка перерисуется

private:
    void relayout();
    void notifyChanged();

    QSplitter *m_rows = nullptr;      // вертикальный: верхняя и нижняя строки
    QSplitter *m_row[2] = {nullptr, nullptr};
    QList<Pane *> m_panes;
    QPointer<Pane> m_active;
    QTimer *m_changeTimer = nullptr;
};

// Рабочая область, в которой лежит виджет (или nullptr)
Workspace *workspaceOf(const QWidget *w);
