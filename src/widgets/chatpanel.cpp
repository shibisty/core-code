#include "chatpanel.h"
#include "aichatpage.h"
#include "aisettingsdialog.h"

#include <QVBoxLayout>

ChatPanel::ChatPanel(QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("chatPanel"));
    setFrameShape(QFrame::NoFrame);
    setMinimumWidth(260);

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    m_page = new AiChatPage(QString(), this);
    lay->addWidget(m_page, 1);
    connect(m_page, &AiChatPage::openSettingsRequested, this, &ChatPanel::openSettings);
    connect(m_page, &AiChatPage::openPathRequested, this, &ChatPanel::openPathRequested);
}

void ChatPanel::focusInput()
{
    m_page->focusInput();
}

void ChatPanel::askAbout(const QStringList &localPaths)
{
    m_page->attach(localPaths);
}

void ChatPanel::openSettings()
{
    AiSettingsDialog dlg(this);
    dlg.exec();
    m_page->updateHeader(); // модель или сервис могли смениться
    m_page->focusInput();
}
