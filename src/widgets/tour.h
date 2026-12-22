#pragma once

#include <QPointer>
#include <QWidget>
#include <functional>

class QLabel;
class QPushButton;
class QFrame;

// Короткая экскурсия по окну: затемнение с «окном» вокруг нужной части
// интерфейса и подсказка рядом с ней (Назад / Далее / Пропустить).
// Esc — закрыть, Enter или → — дальше, ← — назад.
class TourOverlay : public QWidget
{
    Q_OBJECT
public:
    struct Step {
        std::function<QWidget *()> target; // nullptr или пусто — подсказка по центру
        QString title;
        QString text;
    };

    TourOverlay(QWidget *host, const QList<Step> &steps);
    void start();

signals:
    void finished(bool completed); // false — пропустили

protected:
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    void showStep(int i);
    void finish(bool completed);
    QRect targetRect() const;     // в координатах оверлея; пусто — цели нет
    void placeBubble();

    QPointer<QWidget> m_host;
    QList<Step> m_steps;
    int m_index = 0;
    QFrame *m_bubble;
    QLabel *m_counter;
    QLabel *m_title;
    QLabel *m_text;
    QPushButton *m_back;
    QPushButton *m_next;
    QPushButton *m_skip;
};
