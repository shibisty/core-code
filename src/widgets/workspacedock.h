#pragma once

#include <QList>
#include <QPointer>
#include <QWidget>

class QHBoxLayout;
class QToolButton;
class Workspace;

// Плитка рабочей области: квадрат в цвете области, внутри схема панелей
// (1–4). Щелчок — переключиться, правая кнопка — меню, двойной щелчок —
// переименовать. Название и список вкладок — во всплывающей подсказке.
class WorkspaceTile : public QWidget
{
    Q_OBJECT
public:
    explicit WorkspaceTile(Workspace *ws, QWidget *parent = nullptr);
    Workspace *workspace() const { return m_ws; }
    void setCurrent(bool on);
    QSize sizeHint() const override { return QSize(34, 24); }

signals:
    void activated(Workspace *ws);
    void contextRequested(Workspace *ws, const QPoint &globalPos);
    void renameRequested(Workspace *ws);

protected:
    void paintEvent(QPaintEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    bool event(QEvent *e) override;
    void enterEvent(QEnterEvent *e) override;
    void leaveEvent(QEvent *e) override;

private:
    QPointer<Workspace> m_ws;
    bool m_current = false;
    bool m_hover = false;
};

// Полоса внизу окна с плитками рабочих областей и кнопкой «+».
class WorkspaceDock : public QWidget
{
    Q_OBJECT
public:
    explicit WorkspaceDock(QWidget *parent = nullptr);

    void setWorkspaces(const QList<Workspace *> &list, Workspace *current);
    void setAddEnabled(bool on);
    void setCloseEnabled(bool on);

signals:
    void activated(Workspace *ws);
    void addRequested();
    void renameRequested(Workspace *ws);
    void closeRequested(Workspace *ws);
    void colorChosen(Workspace *ws, const QColor &color);

protected:
    void paintEvent(QPaintEvent *e) override;
    void changeEvent(QEvent *e) override;

private:
    void showContextMenu(Workspace *ws, const QPoint &globalPos);

    QHBoxLayout *m_lay = nullptr;
    QToolButton *m_add = nullptr;
    QList<WorkspaceTile *> m_tiles;
    bool m_closeEnabled = true;
};
