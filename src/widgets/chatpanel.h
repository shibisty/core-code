#pragma once

#include <QFrame>

class AiChatPage;

// Правая боковая панель: чат с ИИ (AiChatPage). Настройки ИИ открываются отсюда же.
class ChatPanel : public QFrame
{
    Q_OBJECT
public:
    explicit ChatPanel(QWidget *parent = nullptr);

    AiChatPage *page() const { return m_page; }
    void focusInput();
    void askAbout(const QStringList &localPaths); // прикрепить файлы к сообщению

signals:
    void openPathRequested(const QString &localPath);

private:
    void openSettings();

    AiChatPage *m_page = nullptr;
};
