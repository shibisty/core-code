#include "toolregistry.h"
#include <QCoreApplication>

QString ToolInfo::title() const
{
    return QCoreApplication::translate("Tools", titleKey);
}

ToolRegistry &ToolRegistry::instance()
{
    static ToolRegistry r;
    return r;
}

void ToolRegistry::registerTool(const ToolInfo &info)
{
    for (auto &t : m_tools) {
        if (t.id == info.id) {
            t = info;
            return;
        }
    }
    m_tools.push_back(info);
}

const ToolInfo *ToolRegistry::find(const QString &id) const
{
    for (const auto &t : m_tools)
        if (t.id == id)
            return &t;
    return nullptr;
}
