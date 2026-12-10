#include "chatpanel.h"

#include <QEvent>
#include <QLabel>
#include <QVBoxLayout>

ChatPanel::ChatPanel(QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("chatPanel"));
    setFrameShape(QFrame::NoFrame);
    setMinimumWidth(240);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("chatHeader"));
    lay->addWidget(m_title);

    m_placeholder = new QLabel(this);
    m_placeholder->setObjectName(QStringLiteral("chatPlaceholder"));
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setWordWrap(true);
    lay->addWidget(m_placeholder, 1);

    retranslate();
}

void ChatPanel::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange)
        retranslate();
    QFrame::changeEvent(event);
}

void ChatPanel::retranslate()
{
    m_title->setText(tr("Chat"));
    m_placeholder->setText(tr("LLM chat will be here"));
}
