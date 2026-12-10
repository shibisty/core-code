#include "workspace.h"
#include "pane.h"

#include <QSplitter>
#include <QStringList>
#include <QTabBar>
#include <QTimer>
#include <QVBoxLayout>

Workspace::Workspace(const QString &name_, const QColor &color_, QWidget *parent)
    : QWidget(parent), name(name_), color(color_)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);

    m_rows = new QSplitter(Qt::Vertical, this);
    m_rows->setChildrenCollapsible(false);
    m_rows->setHandleWidth(4);
    for (QSplitter *&r : m_row) {
        r = new QSplitter(Qt::Horizontal, m_rows);
        r->setChildrenCollapsible(false);
        r->setHandleWidth(4);
        m_rows->addWidget(r);
    }
    lay->addWidget(m_rows);

    m_changeTimer = new QTimer(this);
    m_changeTimer->setSingleShot(true);
    m_changeTimer->setInterval(60);
    connect(m_changeTimer, &QTimer::timeout, this, &Workspace::layoutChanged);
}

Pane *Workspace::activePane() const
{
    if (m_active)
        return m_active;
    return m_panes.isEmpty() ? nullptr : m_panes.first();
}

void Workspace::setActivePane(Pane *pane)
{
    if (!pane || !m_panes.contains(pane))
        return;
    const bool changed = (m_active != pane);
    m_active = pane;
    for (Pane *p : std::as_const(m_panes))
        p->setActive(p == pane);
    if (changed)
        emit activePaneChanged(pane);
}

Pane *Workspace::addPane()
{
    if (m_panes.size() >= kMaxPanes)
        return nullptr;

    auto *p = new Pane(this);
    m_panes << p;
    connect(p, &Pane::activated, this, &Workspace::setActivePane);
    connect(p, &Pane::tabsChanged, this, &Workspace::notifyChanged);
    connect(p, &QTabWidget::currentChanged, this, &Workspace::notifyChanged);
    connect(p, &Pane::splitRequested, this, [this](Pane *) { addPane(); });
    connect(p, &Pane::closePaneRequested, this, [this](Pane *q) { closePane(q); });
    emit paneAdded(p);

    relayout();
    setActivePane(p);
    return p;
}

bool Workspace::closePane(Pane *pane)
{
    const int idx = m_panes.indexOf(pane);
    if (idx < 0 || m_panes.size() <= 1)
        return false;

    Pane *target = m_panes.at(idx > 0 ? idx - 1 : 1);
    while (pane->count() > 0) {
        QWidget *w = pane->widget(0);
        const QString text = pane->tabText(0);
        const QString tip = pane->tabToolTip(0);
        pane->removeTab(0);
        const int ni = target->addTab(w, text);
        target->setTabToolTip(ni, tip);
    }

    m_panes.removeAt(idx);
    if (m_active == pane)
        m_active = nullptr;
    pane->setParent(nullptr); // сразу выйти из сплиттера, иначе setSizes() собьётся
    pane->deleteLater();

    relayout();
    setActivePane(target);
    return true;
}

void Workspace::relayout()
{
    const int n = m_panes.size();
    QList<Pane *> top, bottom;
    if (n == 1) {
        top = {m_panes[0]};
    } else if (n == 2) {
        top = {m_panes[0], m_panes[1]};
    } else if (n > 2) {
        top = {m_panes[0], m_panes[1]};
        bottom = m_panes.mid(2);
    }
    for (int i = 0; i < top.size(); ++i)
        m_row[0]->insertWidget(i, top[i]);
    for (int i = 0; i < bottom.size(); ++i)
        m_row[1]->insertWidget(i, bottom[i]);
    for (Pane *p : std::as_const(m_panes)) {
        p->show();
        p->setSplitEnabled(n < kMaxPanes);
        p->setCloseEnabled(n > 1);
    }
    m_row[1]->setVisible(!bottom.isEmpty());
    m_row[0]->setSizes(QList<int>(qMax(1, int(top.size())), 1000));
    if (!bottom.isEmpty())
        m_row[1]->setSizes(QList<int>(bottom.size(), 1000));
    m_rows->setSizes({1000, bottom.isEmpty() ? 0 : 1000});
    notifyChanged();
}

int Workspace::tabCount() const
{
    int n = 0;
    for (Pane *p : m_panes)
        n += p->count();
    return n;
}

QString Workspace::tooltipHtml() const
{
    QStringList lines{QStringLiteral("<b>%1</b>").arg(name.toHtmlEscaped())};
    int k = 1;
    for (Pane *p : m_panes) {
        QStringList titles;
        for (int i = 0; i < p->count(); ++i)
            titles << p->tabText(i).toHtmlEscaped();
        lines << QStringLiteral("%1 %2: %3")
                     .arg(tr("Pane"))
                     .arg(k++)
                     .arg(titles.isEmpty() ? QStringLiteral("—") : titles.join(QStringLiteral(", ")));
    }
    return lines.join(QStringLiteral("<br>"));
}

QList<QColor> Workspace::palette()
{
    return {QColor(0x3b82f6), QColor(0x22c55e), QColor(0xf97316), QColor(0xa855f7),
            QColor(0xef4444), QColor(0x14b8a6), QColor(0xeab308), QColor(0xec4899)};
}

void Workspace::notifyChanged()
{
    m_changeTimer->start(); // отложенно: плитка перерисуется один раз
}

Workspace *workspaceOf(const QWidget *w)
{
    for (const QWidget *p = w; p; p = p->parentWidget()) {
        if (auto *ws = qobject_cast<const Workspace *>(p))
            return const_cast<Workspace *>(ws);
    }
    return nullptr;
}
