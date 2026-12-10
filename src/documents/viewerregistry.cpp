#include "viewerregistry.h"

#include <QFileInfo>

ViewerRegistry &ViewerRegistry::instance()
{
    static ViewerRegistry reg;
    return reg;
}

void ViewerRegistry::registerExtensions(const QStringList &extensions, Factory factory)
{
    for (const QString &ext : extensions)
        m_byExtension[ext.toLower()] = factory;
}

void ViewerRegistry::setDefaultFactory(Factory factory)
{
    m_defaultFactory = std::move(factory);
}

DocumentView *ViewerRegistry::create(const QString &fileName, QWidget *parent) const
{
    QString ext = QFileInfo(fileName).suffix().toLower();
    auto it = m_byExtension.find(ext);
    if (it != m_byExtension.end())
        return (*it)(parent);
    if (m_defaultFactory)
        return m_defaultFactory(parent);
    return nullptr;
}

DocumentView *ViewerRegistry::createByExtensionHint(const QString &extensionHint, QWidget *parent) const
{
    auto it = m_byExtension.find(extensionHint.toLower());
    if (it != m_byExtension.end())
        return (*it)(parent);
    return nullptr;
}
