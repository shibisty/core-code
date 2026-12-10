#pragma once

#include "toolview.h"

class QLineEdit;
class QPlainTextEdit;
class QPushButton;

// «Выполнить команду»: запускает команду на сервере (или локально) через
// собственное подключение BackendWorker. Заодно — сквозная проверка
// асинхронного слоя: окно не подвисает, пока команда работает.
class CommandView : public ToolView
{
    Q_OBJECT
public:
    CommandView(ToolHost *host, QWidget *parent = nullptr);

    QString toolId() const override { return QStringLiteral("command"); }
    QString toolTitle() const override;
    void applyTheme(const Theme &t) override;

protected:
    void changeEvent(QEvent *e) override;

private:
    void run();
    void retranslate();

    ToolHost *m_host;
    QLineEdit *m_input;
    QPushButton *m_runButton;
    QPlainTextEdit *m_output;
    bool m_running = false;
};
