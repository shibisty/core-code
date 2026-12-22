#include "connectionindicator.h"

#include <QDateTime>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QtMath>

ConnectionIndicator::ConnectionIndicator(QWidget *parent) : QWidget(parent)
{
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred); // строка состояния не должна сжимать текст
    m_timer = new QTimer(this);
    m_timer->setInterval(80);
    connect(m_timer, &QTimer::timeout, this, [this] {
        m_spin = (m_spin + 1) % 12;
        update();
        const QSize hint = sizeHint();
        if (hint != m_lastHint) { // появился или вырос счётчик секунд
            m_lastHint = hint;
            updateGeometry();
        }
    });
    updateA11y();
}

void ConnectionIndicator::setState(State state, const QString &text, const QString &detail)
{
    m_state = state;
    m_text = text;
    m_detail = detail;
    m_retryAtMs = 0;
    if (busy())
        m_startedMs = QDateTime::currentMSecsSinceEpoch(); // секунды — от начала этой попытки
    if (busy())
        m_timer->start();
    else
        m_timer->stop();
    updateGeometry();
    update();
    updateA11y();
}

void ConnectionIndicator::setRetryIn(int ms)
{
    m_retryAtMs = QDateTime::currentMSecsSinceEpoch() + ms;
    update();
}

void ConnectionIndicator::setDetail(const QString &detail)
{
    m_detail = detail;
    m_retryAtMs = 0; // пошёл новый этап — ожидание закончилось
    updateGeometry();
    update();
    updateA11y();
}

QString ConnectionIndicator::fullText() const
{
    QString t = m_text;
    if (!m_detail.isEmpty())
        t += QStringLiteral(" \u2014 ") + m_detail;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (busy() && m_retryAtMs > now) {
        t += tr(" \u2014 next attempt in %1 s").arg((m_retryAtMs - now + 999) / 1000);
    } else if (busy()) {
        const qint64 sec = (now - m_startedMs) / 1000;
        if (sec >= 2)
            t += QStringLiteral("  %1 s").arg(sec);
    }
    return t;
}

QColor ConnectionIndicator::dotColor() const
{
    switch (m_state) {
    case Connected: return QColor(0x2e, 0xa0, 0x43);     // зелёный
    case Connecting:
    case Reconnecting: return QColor(0xd2, 0x99, 0x22);  // жёлтый
    case Lost: return QColor(0xd1, 0x34, 0x38);          // красный
    case Disconnected: break;
    }
    return palette().color(QPalette::Disabled, QPalette::WindowText);
}

QSize ConnectionIndicator::sizeHint() const
{
    const QFontMetrics fm(font());
    const int h = fm.height() + 6;
    const int d = qMax(8, fm.height() / 2);
    // Запас под знаки, которых нет в шрифте (…, ·, —): их ширина в fallback-шрифте больше
    const int textW = QFontMetrics(font()).boundingRect(fullText()).width() + fm.averageCharWidth() * 2;
    return QSize(qMin(textW + d + 16, 640), h);
}

void ConnectionIndicator::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect r = rect();
    if (m_hover || hasFocus()) {
        QColor bg = palette().color(QPalette::Highlight);
        bg.setAlpha(60);
        p.fillRect(r, bg);
    }
    const int d = qMax(8, fontMetrics().height() / 2);
    const QPointF c(6 + d / 2.0, r.height() / 2.0);
    if (busy()) {
        // Вращающееся кольцо из 12 точек — подключение идёт, программа не зависла
        for (int i = 0; i < 12; ++i) {
            const double a = (i * 30.0) * M_PI / 180.0;
            QColor col = dotColor();
            col.setAlphaF(0.15 + 0.85 * ((i - m_spin + 12) % 12) / 11.0);
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            const QPointF pt(c.x() + qCos(a) * d * 0.55, c.y() + qSin(a) * d * 0.55);
            p.drawEllipse(pt, d * 0.13, d * 0.13);
        }
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(dotColor());
        p.drawEllipse(c, d / 2.0, d / 2.0);
        if (m_state == Disconnected) { // пустой кружок, не точка — различимо не только цветом
            p.setBrush(palette().color(QPalette::Window));
            p.drawEllipse(c, d / 2.0 - 2, d / 2.0 - 2);
        }
    }
    p.setPen(m_state == Lost ? dotColor() : palette().color(QPalette::WindowText));
    const QRect tr = r.adjusted(d + 12, 0, -4, 0);
    p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(fullText(), Qt::ElideRight, tr.width()));
}

void ConnectionIndicator::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton || e->button() == Qt::RightButton)
        emit clicked(mapToGlobal(QPoint(0, 0)));
}

void ConnectionIndicator::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) {
        emit clicked(mapToGlobal(QPoint(0, 0)));
        return;
    }
    QWidget::keyPressEvent(e);
}

void ConnectionIndicator::enterEvent(QEnterEvent *e)
{
    m_hover = true;
    update();
    QWidget::enterEvent(e);
}

void ConnectionIndicator::leaveEvent(QEvent *e)
{
    m_hover = false;
    update();
    QWidget::leaveEvent(e);
}

void ConnectionIndicator::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::FontChange || e->type() == QEvent::PaletteChange)
        updateGeometry();
    QWidget::changeEvent(e);
}

void ConnectionIndicator::updateA11y()
{
    const QString t = m_detail.isEmpty() ? m_text : m_text + QStringLiteral(" \u2014 ") + m_detail;
    setToolTip(t);
    setAccessibleName(t);
}
