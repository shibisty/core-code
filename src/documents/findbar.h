#pragma once

#include <QFrame>

class QsciScintilla;
class QLineEdit;
class QLabel;
class QToolButton;
class QWidget;

// Панель «Найти / Заменить» под редактором: регистр, слово целиком, регулярные
// выражения, по кругу; Enter — следующее, Shift+Enter — предыдущее, Esc — закрыть.
class FindBar : public QFrame
{
    Q_OBJECT
public:
    FindBar(QsciScintilla *editor, QWidget *parent = nullptr);

    void open(bool replace);           // показать, подставить выделение, фокус в поле
    bool findNext(bool backwards);     // F3 / Shift+F3 (работает и при закрытой панели)

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void changeEvent(QEvent *e) override;

private:
    bool find(bool backwards, bool fromSelectionStart);
    void replaceOne();
    void replaceAll();
    void updateCount();
    void retranslate();
    bool regexValid() const;

    QsciScintilla *m_editor;
    QLineEdit *m_find;
    QLineEdit *m_replace;
    QWidget *m_replaceRow;
    QToolButton *m_case;
    QToolButton *m_word;
    QToolButton *m_regex;
    QToolButton *m_prev;
    QToolButton *m_next;
    QToolButton *m_replaceBtn;
    QToolButton *m_replaceAllBtn;
    QToolButton *m_close;
    QLabel *m_status;
};
