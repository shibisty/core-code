#pragma once

#include <QColor>
#include <QWidget>

class QTimer;

// Состояние подключения в левом углу строки состояния: цветная точка и
// текст. Пока идёт подключение или переподключение — вращающийся индикатор,
// этап ("Signing in as dev…") и прошедшее время. Щелчок — меню действий
// (переподключить, отменить, отключиться), его строит MainWindow.
class ConnectionIndicator : public QWidget
{
    Q_OBJECT
public:
    enum State { Disconnected, Connecting, Connected, Reconnecting, Lost };

    explicit ConnectionIndicator(QWidget *parent = nullptr);

    void setState(State state, const QString &text, const QString &detail = QString());
    void setDetail(const QString &detail);   // этап подключения, не меняя состояние
    void setRetryIn(int ms);                 // пауза перед следующей попыткой: живой обратный отсчёт
    State state() const { return m_state; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void clicked(const QPoint &globalPos);

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void enterEvent(QEnterEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void changeEvent(QEvent *e) override;

private:
    bool busy() const { return m_state == Connecting || m_state == Reconnecting; }
    QString fullText() const;
    QColor dotColor() const;
    void updateA11y();

    State m_state = Disconnected;
    QString m_text;
    QString m_detail;
    qint64 m_startedMs = 0;   // начало подключения — для счётчика секунд
    qint64 m_retryAtMs = 0;   // когда следующая попытка (0 — не ждём)
    int m_spin = 0;
    QSize m_lastHint;
    bool m_hover = false;
    QTimer *m_timer;
};
