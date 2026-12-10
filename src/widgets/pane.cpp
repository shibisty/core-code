#include "pane.h"

#include <QAction>
#include <QEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>

Pane::Pane(QWidget *parent) : QTabWidget(parent)
{
    setTabsClosable(true);
    setDocumentMode(true);
    setMovable(true);
    setProperty("active", false);

    tabBar()->installEventFilter(this);
    tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int i = tabBar()->tabAt(pos);
        if (i >= 0)
            emit tabContextMenuRequested(this, i, tabBar()->mapToGlobal(pos));
    });

    // Меню панели — в правом углу строки вкладок
    m_menuButton = new QToolButton(this);
    m_menuButton->setText(QStringLiteral("⋮")); // ⋮
    m_menuButton->setAutoRaise(true);
    m_menuButton->setCursor(Qt::PointingHandCursor);
    m_menuButton->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(m_menuButton);
    m_actSplit = menu->addAction(QString());
    m_actClose = menu->addAction(QString());
    connect(m_actSplit, &QAction::triggered, this, [this] { emit splitRequested(this); });
    connect(m_actClose, &QAction::triggered, this, [this] { emit closePaneRequested(this); });
    m_menuButton->setMenu(menu);
    setCornerWidget(m_menuButton, Qt::TopRightCorner);

    m_hint = new QLabel(this);
    m_hint->setObjectName(QStringLiteral("paneHint"));
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setWordWrap(true);
    m_hint->setAttribute(Qt::WA_TransparentForMouseEvents);

    retranslate();
    updateHint();
}

void Pane::setActive(bool on)
{
    if (m_active == on)
        return;
    m_active = on;
    setProperty("active", on);
    // Динамическое свойство само QSS не перечитывает — перерисовываем вручную
    for (QWidget *w : {static_cast<QWidget *>(this), static_cast<QWidget *>(tabBar())}) {
        w->style()->unpolish(w);
        w->style()->polish(w);
        w->update();
    }
}

void Pane::setSplitEnabled(bool on) { m_actSplit->setEnabled(on); }
void Pane::setCloseEnabled(bool on) { m_actClose->setEnabled(on); }

bool Pane::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == tabBar() && event->type() == QEvent::MouseButtonPress)
        emit activated(this);
    return QTabWidget::eventFilter(watched, event);
}

void Pane::mousePressEvent(QMouseEvent *event)
{
    emit activated(this);
    QTabWidget::mousePressEvent(event);
}

void Pane::resizeEvent(QResizeEvent *event)
{
    QTabWidget::resizeEvent(event);
    m_hint->setGeometry(0, tabBar()->height(), width(), qMax(0, height() - tabBar()->height()));
}

void Pane::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange)
        retranslate();
    QTabWidget::changeEvent(event);
}

void Pane::tabInserted(int index)
{
    QTabWidget::tabInserted(index);
    updateHint();
    emit tabsChanged();
}

void Pane::tabRemoved(int index)
{
    QTabWidget::tabRemoved(index);
    updateHint();
    emit tabsChanged();
}

void Pane::retranslate()
{
    m_actSplit->setText(tr("Split Pane"));
    m_actClose->setText(tr("Close Pane"));
    m_menuButton->setToolTip(tr("Pane menu"));
    m_hint->setText(tr("Empty pane.\nOpen a file from the tree — it appears in the active pane."));
}

void Pane::updateHint()
{
    m_hint->setVisible(count() == 0);
    if (count() == 0)
        m_hint->raise();
}
