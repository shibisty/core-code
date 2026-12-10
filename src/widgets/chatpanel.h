#pragma once

#include <QFrame>

class QLabel;

// Правая боковая панель под чат с LLM. Пока пустая — только выделенная
// область с заголовком; сам чат (сообщения, ввод, выбор модели) будет
// добавлен сюда же.
class ChatPanel : public QFrame
{
    Q_OBJECT
public:
    explicit ChatPanel(QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *event) override;

private:
    void retranslate();

    QLabel *m_title = nullptr;
    QLabel *m_placeholder = nullptr;
};
