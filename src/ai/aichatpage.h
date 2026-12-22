#pragma once

#include "aiclient.h"
#include "aitools.h"

#include <QJsonArray>
#include <QStringList>
#include <QWidget>

#include <functional>

class QFrame;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTextBrowser;
class QTimer;
class QToolButton;

// Чат с моделью (перенесён из Проводника 2): модель видит, что открыто в Core Code, и
// работает с файлами подключения через AiTools. Изменения — с подтверждением прямо в
// чате (или как задано в настройках). Локальные файлы можно прикрепить перетаскиванием.
// Чаты сохраняются и открываются из истории.
class AiChatPage : public QWidget
{
    Q_OBJECT
public:
    explicit AiChatPage(const QString &chatId = QString(), QWidget *parent = nullptr);
    ~AiChatPage() override;

    QString chatId() const { return m_id; }
    QString title() const;
    void attach(const QStringList &paths);
    void focusInput();
    void updateHeader();            // модель могла смениться в настройках

    static QString chatsDir();

signals:
    void titleChanged(const QString &title);
    void openSettingsRequested();
    void openPathRequested(const QString &path);

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void changeEvent(QEvent *e) override; // тема сменилась — перерисовать (цвета ссылок и подписей вшиты в HTML)

private:
    void send();
    void stop();
    void startTurn();
    void onFinished(const QJsonObject &assistant, const QString &stopReason);
    void runTools(const QJsonArray &calls, int index, QJsonArray results);
    void askConfirm(const QString &title, const QString &details, std::function<void(bool)> done);
    void answerConfirm(bool allow, bool always);
    void setBusy(bool busy);
    void render();
    void renderLive();
    void appendNotice(const QString &html);
    void updateAttachments();
    void newChat();
    void load(const QString &id);
    void save();
    void showHistoryMenu();
    QJsonArray buildUserContent(const QString &text, QStringList *notes);

    QString m_id;
    QJsonArray m_messages;          // формат Anthropic Messages
    QStringList m_attachments;
    QString m_live;                 // текст ответа, который сейчас печатается
    QString m_liveTool;             // инструмент, который модель сейчас вызывает
    QString m_lastError;
    int m_steps = 0;                // шагов с инструментами в текущем ответе
    bool m_busy = false;
    bool m_stopped = false;
    bool m_allowAll = false;        // «разрешать всё в этом чате»
    std::function<void(bool)> m_pendingConfirm;

    AiStream *m_stream;
    QLabel *m_model;
    QToolButton *m_history;
    QTextBrowser *m_view;
    QFrame *m_confirmBar;
    QLabel *m_confirmText;
    QFrame *m_attachBar;
    QLabel *m_attachText;
    QPlainTextEdit *m_input;
    QPushButton *m_send;
    QTimer *m_renderTimer;
    int m_liveStart = -1;           // позиция начала «живого» ответа в документе
    bool m_liveContinues = false;   // продолжение ответа ИИ после инструментов
};
