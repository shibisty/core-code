#include "bottompanel.h"
#include "toolview.h"

BottomPanel::BottomPanel(QWidget *parent) : QTabWidget(parent)
{
    setObjectName(QStringLiteral("bottomPanel"));
    setDocumentMode(true);
    setTabsClosable(true);
    setMinimumHeight(80);
    connect(this, &QTabWidget::currentChanged, this, [this](int i) {
        if (QWidget *w = widget(i))
            w->setFocus(Qt::OtherFocusReason);
    });
    connect(this, &QTabWidget::tabCloseRequested, this, [this](int i) {
        QWidget *w = widget(i);
        removeTab(i);
        delete w;
        if (count() == 0)
            emit emptied();
    });
}

void BottomPanel::addToolTab(ToolView *view)
{
    const int i = addTab(view, view->toolTitle());
    setCurrentIndex(i);
}

ToolView *BottomPanel::findTool(const QString &toolId) const
{
    for (int i = 0; i < count(); ++i) {
        auto *v = qobject_cast<ToolView *>(widget(i));
        if (v && v->toolId() == toolId)
            return v;
    }
    return nullptr;
}

QList<ToolView *> BottomPanel::tools() const
{
    QList<ToolView *> out;
    for (int i = 0; i < count(); ++i)
        if (auto *v = qobject_cast<ToolView *>(widget(i)))
            out << v;
    return out;
}
