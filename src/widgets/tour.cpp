#include "tour.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

TourOverlay::TourOverlay(QWidget *host, const QList<Step> &steps)
    : QWidget(host), m_host(host), m_steps(steps)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setFocusPolicy(Qt::StrongFocus);
    host->installEventFilter(this); // окно меняет размер — оверлей и подсказка следом

    m_bubble = new QFrame(this);
    m_bubble->setObjectName(QStringLiteral("tourBubble"));
    const QPalette pal = host->palette();
    m_bubble->setStyleSheet(QStringLiteral(
        "#tourBubble { background:%1; border:2px solid %2; border-radius:8px; }"
        "#tourBubble QLabel { background:transparent; color:%3; }"
        "#tourBubble QPushButton { padding:4px 14px; }")
        .arg(pal.color(QPalette::Window).name(), pal.color(QPalette::Highlight).name(),
             pal.color(QPalette::WindowText).name()));
    m_bubble->setFixedWidth(360);
    auto *lay = new QVBoxLayout(m_bubble);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(8);
    m_counter = new QLabel(m_bubble);
    m_counter->setEnabled(false);
    m_title = new QLabel(m_bubble);
    QFont tf = m_title->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.15);
    m_title->setFont(tf);
    m_title->setWordWrap(true);
    m_text = new QLabel(m_bubble);
    m_text->setWordWrap(true);
    m_text->setTextFormat(Qt::RichText);
    lay->addWidget(m_counter);
    lay->addWidget(m_title);
    lay->addWidget(m_text);
    auto *btns = new QHBoxLayout;
    m_skip = new QPushButton(tr("Skip Tour"), m_bubble);
    m_skip->setFlat(true);
    m_back = new QPushButton(tr("Back"), m_bubble);
    m_next = new QPushButton(m_bubble);
    m_next->setDefault(true);
    btns->addWidget(m_skip);
    btns->addStretch(1);
    btns->addWidget(m_back);
    btns->addWidget(m_next);
    lay->addLayout(btns);
    connect(m_skip, &QPushButton::clicked, this, [this] { finish(false); });
    connect(m_back, &QPushButton::clicked, this, [this] { showStep(m_index - 1); });
    connect(m_next, &QPushButton::clicked, this, [this] {
        if (m_index + 1 >= m_steps.size())
            finish(true);
        else
            showStep(m_index + 1);
    });
}

void TourOverlay::start()
{
    setGeometry(m_host->rect());
    show();
    raise();
    setFocus();
    showStep(0);
}

QRect TourOverlay::targetRect() const
{
    if (m_index < 0 || m_index >= m_steps.size() || !m_steps[m_index].target)
        return QRect();
    QWidget *w = m_steps[m_index].target();
    if (!w || !w->isVisible())
        return QRect();
    const QPoint tl = w->mapTo(m_host, QPoint(0, 0));
    return QRect(tl, w->size()).adjusted(-4, -4, 4, 4).intersected(rect());
}

void TourOverlay::showStep(int i)
{
    if (i < 0 || i >= m_steps.size())
        return;
    m_index = i;
    const Step &s = m_steps[i];
    m_counter->setText(tr("%1 of %2").arg(i + 1).arg(m_steps.size()));
    m_title->setText(s.title);
    m_text->setText(s.text);
    m_back->setVisible(i > 0);
    m_next->setText(i + 1 >= m_steps.size() ? tr("Finish") : tr("Next"));
    m_skip->setVisible(i + 1 < m_steps.size());
    m_bubble->adjustSize();
    placeBubble();
    update();
    m_next->setFocus();
}

void TourOverlay::placeBubble()
{
    const QRect t = targetRect();
    // Ширина подсказки фиксирована; высота — по переносу текста при этой ширине
    const int bw = m_bubble->width();
    const int bh = m_bubble->layout()->hasHeightForWidth() ? m_bubble->layout()->totalHeightForWidth(bw)
                                                           : m_bubble->sizeHint().height();
    const QSize b(bw, bh);
    const int gap = 14;
    QPoint pos;
    if (t.isEmpty()) {
        pos = rect().center() - QPoint(b.width() / 2, b.height() / 2);
    } else if (t.right() + gap + b.width() <= width()) {        // справа
        pos = QPoint(t.right() + gap, t.top());
    } else if (t.left() - gap - b.width() >= 0) {               // слева
        pos = QPoint(t.left() - gap - b.width(), t.top());
    } else if (t.bottom() + gap + b.height() <= height()) {     // снизу
        pos = QPoint(t.left(), t.bottom() + gap);
    } else if (t.top() - gap - b.height() >= 0) {              // сверху
        pos = QPoint(t.left(), t.top() - gap - b.height());
    } else {                                                    // цель во всё окно — по центру цели
        pos = t.center() - QPoint(b.width() / 2, b.height() / 2);
    }
    pos.setX(qBound(8, pos.x(), qMax(8, width() - b.width() - 8)));
    pos.setY(qBound(8, pos.y(), qMax(8, height() - b.height() - 8)));
    m_bubble->setGeometry(QRect(pos, b));
}

void TourOverlay::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath dim;
    dim.addRect(rect());
    const QRect t = targetRect();
    if (!t.isEmpty()) {
        QPainterPath hole;
        hole.addRoundedRect(t, 6, 6);
        dim = dim.subtracted(hole);
    }
    p.fillPath(dim, QColor(0, 0, 0, 140));
    if (!t.isEmpty()) {
        p.setPen(QPen(palette().color(QPalette::Highlight), 3));
        p.drawRoundedRect(t, 6, 6);
    }
}

void TourOverlay::keyPressEvent(QKeyEvent *e)
{
    switch (e->key()) {
    case Qt::Key_Escape: finish(false); return;
    case Qt::Key_Right:
    case Qt::Key_Return:
    case Qt::Key_Enter: m_next->click(); return;
    case Qt::Key_Left: if (m_index > 0) showStep(m_index - 1); return;
    default: break;
    }
    QWidget::keyPressEvent(e);
}

void TourOverlay::mousePressEvent(QMouseEvent *e)
{
    e->accept(); // щелчки мимо подсказки не доходят до окна под оверлеем
}

bool TourOverlay::eventFilter(QObject *obj, QEvent *e)
{
    if (obj == m_host && e->type() == QEvent::Resize) {
        setGeometry(m_host->rect());
        placeBubble();
    }
    return QWidget::eventFilter(obj, e);
}

void TourOverlay::finish(bool completed)
{
    if (m_host)
        m_host->removeEventFilter(this);
    emit finished(completed);
    close();
}
