#pragma once

#include <QTabWidget>

class QLabel;
class QToolButton;
class QAction;

// Одно "рабочее окно" со своими вкладками. В рабочей области (Workspace) их
// может быть от одной до четырёх. Активная панель отмечена цветной линией
// над выбранной вкладкой (динамическое свойство "active" + QSS в MainWindow).
class Pane : public QTabWidget
{
    Q_OBJECT
public:
    explicit Pane(QWidget *parent = nullptr);

    void setActive(bool on);
    bool isActive() const { return m_active; }

    // Доступность пунктов меню панели (⋮): разделить / закрыть.
    void setSplitEnabled(bool on);
    void setCloseEnabled(bool on);

signals:
    void activated(Pane *pane);                  // щелчок по панели или её вкладкам
    void splitRequested(Pane *pane);
    void closePaneRequested(Pane *pane);
    void tabContextMenuRequested(Pane *pane, int index, const QPoint &globalPos);
    void tabsChanged();                          // вкладку добавили/убрали

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void tabInserted(int index) override;
    void tabRemoved(int index) override;

private:
    void retranslate();
    void updateHint();

    bool m_active = false;
    QToolButton *m_menuButton = nullptr;
    QAction *m_actSplit = nullptr;
    QAction *m_actClose = nullptr;
    QLabel *m_hint = nullptr; // подсказка в пустой панели
};
