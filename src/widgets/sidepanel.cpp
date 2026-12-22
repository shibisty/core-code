#include "sidepanel.h"

#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

SidePanel::SidePanel(QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("rightPanel"));
    setFrameShape(QFrame::NoFrame);
    setMinimumWidth(260);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    m_tabs->tabBar()->setExpanding(false);
    m_tabs->tabBar()->setDrawBase(false);
    lay->addWidget(m_tabs);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int i) {
        const QString id = m_tabs->tabBar()->tabData(i).toString();
        ensurePage(id);
        emit currentChanged(id);
    });
}

int SidePanel::indexOf(const QString &id) const
{
    for (int i = 0; i < m_tabs->count(); ++i)
        if (m_tabs->tabBar()->tabData(i).toString() == id)
            return i;
    return -1;
}

void SidePanel::addPage(const QString &id, const QString &title, QWidget *page)
{
    QSignalBlocker block(m_tabs); // первая вкладка не должна дёргать currentChanged до настройки окна
    const int i = m_tabs->addTab(page, title);
    m_tabs->tabBar()->setTabData(i, id);
}

void SidePanel::addLazyPage(const QString &id, const QString &title, std::function<QWidget *()> factory)
{
    auto *placeholder = new QWidget(m_tabs);
    QSignalBlocker block(m_tabs);
    const int i = m_tabs->addTab(placeholder, title);
    m_tabs->tabBar()->setTabData(i, id);
    m_factories.insert(id, std::move(factory));
}

QWidget *SidePanel::ensurePage(const QString &id)
{
    const int i = indexOf(id);
    if (i < 0)
        return nullptr;
    auto it = m_factories.find(id);
    if (it == m_factories.end())
        return m_tabs->widget(i);
    const auto factory = it.value();
    m_factories.erase(it);
    QWidget *page = factory();
    if (!page)
        return nullptr;
    QWidget *placeholder = m_tabs->widget(i);
    const QString title = m_tabs->tabText(i);
    const bool wasCurrent = m_tabs->currentIndex() == i;
    {
        QSignalBlocker block(m_tabs);
        m_tabs->removeTab(i);
        m_tabs->insertTab(i, page, title);
        m_tabs->tabBar()->setTabData(i, id);
        if (wasCurrent)
            m_tabs->setCurrentIndex(i);
    }
    placeholder->deleteLater();
    emit pageCreated(id, page);
    return page;
}

void SidePanel::setCurrent(const QString &id)
{
    const int i = indexOf(id);
    if (i < 0)
        return;
    ensurePage(id);
    if (m_tabs->currentIndex() != i)
        m_tabs->setCurrentIndex(indexOf(id));
}

QString SidePanel::currentId() const
{
    return m_tabs->tabBar()->tabData(m_tabs->currentIndex()).toString();
}

QWidget *SidePanel::page(const QString &id) const
{
    const int i = indexOf(id);
    if (i < 0 || m_factories.contains(id))
        return nullptr;
    return m_tabs->widget(i);
}

void SidePanel::setTitle(const QString &id, const QString &title)
{
    if (const int i = indexOf(id); i >= 0)
        m_tabs->setTabText(i, title);
}

QList<QWidget *> SidePanel::pages() const
{
    QList<QWidget *> out;
    for (int i = 0; i < m_tabs->count(); ++i)
        if (!m_factories.contains(m_tabs->tabBar()->tabData(i).toString()))
            out << m_tabs->widget(i);
    return out;
}
