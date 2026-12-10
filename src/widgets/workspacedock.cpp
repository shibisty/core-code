#include "workspacedock.h"
#include "workspace.h"
#include "pane.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QIcon>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QStyle>
#include <QStyleOption>
#include <QToolButton>
#include <QToolTip>

// ---------------------------------------------------------------------
// WorkspaceTile
// ---------------------------------------------------------------------

WorkspaceTile::WorkspaceTile(Workspace *ws, QWidget *parent) : QWidget(parent), m_ws(ws)
{
    setFixedSize(sizeHint());
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
}

void WorkspaceTile::setCurrent(bool on)
{
    m_current = on;
    update();
}

void WorkspaceTile::paintEvent(QPaintEvent *)
{
    if (!m_ws)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const QRectF r = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    QColor fill = m_ws->color;
    fill.setAlpha(m_current ? 255 : (m_hover ? 210 : 150));
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawRoundedRect(r, 5, 5);

    // Текущая область — рамка цвета текста
    if (m_current) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(palette().color(QPalette::WindowText), 1.5));
        p.drawRoundedRect(r, 5, 5);
    }

    // Схема панелей: как раскладывает Workspace::relayout
    const int n = qMax(1, int(m_ws->panes().size()));
    const QRectF g = r.adjusted(5, 5, -5, -5);
    const qreal gap = 1.5;
    QList<QRectF> cells;
    auto row = [&](qreal y, qreal h, int count) {
        const qreal w = (g.width() - gap * (count - 1)) / count;
        for (int i = 0; i < count; ++i)
            cells << QRectF(g.left() + i * (w + gap), y, w, h);
    };
    if (n == 1) {
        row(g.top(), g.height(), 1);
    } else if (n == 2) {
        row(g.top(), g.height(), 2);
    } else {
        const qreal h = (g.height() - gap) / 2;
        row(g.top(), h, 2);
        row(g.top() + h + gap, h, n - 2);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, m_current ? 235 : 190), 1.2));
    for (const QRectF &c : std::as_const(cells))
        p.drawRoundedRect(c, 1.5, 1.5);
}

void WorkspaceTile::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint()) && m_ws)
        emit activated(m_ws);
}

void WorkspaceTile::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && m_ws)
        emit renameRequested(m_ws);
}

void WorkspaceTile::contextMenuEvent(QContextMenuEvent *e)
{
    if (m_ws)
        emit contextRequested(m_ws, e->globalPos());
}

bool WorkspaceTile::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip && m_ws) {
        QToolTip::showText(static_cast<QHelpEvent *>(e)->globalPos(), m_ws->tooltipHtml(), this);
        return true;
    }
    return QWidget::event(e);
}

void WorkspaceTile::enterEvent(QEnterEvent *e)
{
    m_hover = true;
    update();
    QWidget::enterEvent(e);
}

void WorkspaceTile::leaveEvent(QEvent *e)
{
    m_hover = false;
    update();
    QWidget::leaveEvent(e);
}

// ---------------------------------------------------------------------
// WorkspaceDock
// ---------------------------------------------------------------------

WorkspaceDock::WorkspaceDock(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("workspaceDock"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(36);

    m_lay = new QHBoxLayout(this);
    m_lay->setContentsMargins(8, 5, 8, 5);
    m_lay->setSpacing(6);

    m_add = new QToolButton(this);
    m_add->setText(QStringLiteral("+"));
    m_add->setAutoRaise(true);
    m_add->setCursor(Qt::PointingHandCursor);
    m_add->setFixedSize(26, 24);
    connect(m_add, &QToolButton::clicked, this, &WorkspaceDock::addRequested);
    m_lay->addWidget(m_add);
    m_lay->addStretch(1);

    changeEvent(nullptr); // тултип кнопки
}

void WorkspaceDock::changeEvent(QEvent *e)
{
    if (!e || e->type() == QEvent::LanguageChange)
        m_add->setToolTip(tr("New Workspace"));
    if (e)
        QWidget::changeEvent(e);
}

void WorkspaceDock::paintEvent(QPaintEvent *)
{
    QStyleOption opt;
    opt.initFrom(this);
    QPainter p(this);
    style()->drawPrimitive(QStyle::PE_Widget, &opt, &p, this);
}

void WorkspaceDock::setAddEnabled(bool on) { m_add->setEnabled(on); }
void WorkspaceDock::setCloseEnabled(bool on) { m_closeEnabled = on; }

void WorkspaceDock::setWorkspaces(const QList<Workspace *> &list, Workspace *current)
{
    qDeleteAll(m_tiles);
    m_tiles.clear();

    int pos = 0;
    for (Workspace *ws : list) {
        auto *t = new WorkspaceTile(ws, this);
        t->setCurrent(ws == current);
        connect(t, &WorkspaceTile::activated, this, &WorkspaceDock::activated);
        connect(t, &WorkspaceTile::renameRequested, this, &WorkspaceDock::renameRequested);
        connect(t, &WorkspaceTile::contextRequested, this, &WorkspaceDock::showContextMenu);
        m_lay->insertWidget(pos++, t); // плитки — перед кнопкой «+»
        m_tiles << t;
    }
}

void WorkspaceDock::showContextMenu(Workspace *ws, const QPoint &globalPos)
{
    QMenu menu(this);
    menu.addAction(tr("Rename..."), this, [this, ws] { emit renameRequested(ws); });

    QMenu *colors = menu.addMenu(tr("Color"));
    for (const QColor &c : Workspace::palette()) {
        QPixmap pm(14, 14);
        pm.fill(c);
        colors->addAction(QIcon(pm), c.name(), this, [this, ws, c] { emit colorChosen(ws, c); });
    }

    menu.addSeparator();
    QAction *close = menu.addAction(tr("Close Workspace"), this, [this, ws] { emit closeRequested(ws); });
    close->setEnabled(m_closeEnabled);
    menu.exec(globalPos);
}
