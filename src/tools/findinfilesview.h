#pragma once

#include "toolview.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

// «Найти в файлах» (Ctrl+Shift+F): поиск по содержимому всех файлов папки
// текущего подключения. Локально — своим поиском, по SSH — grep на сервере
// (через то же соединение инструментов, что и у ИИ). Результаты сгруппированы
// по файлам; двойной щелчок открывает файл на нужной строке.
class FindInFilesView : public ToolView
{
    Q_OBJECT
public:
    FindInFilesView(ToolHost *host, QWidget *parent = nullptr);

    QString toolId() const override { return QStringLiteral("findinfiles"); }
    QString toolTitle() const override;

    void setQuery(const QString &text);   // подставить выделенный текст и выделить поле
    void setFolder(const QString &dir);

protected:
    void changeEvent(QEvent *e) override;
    void showEvent(QShowEvent *e) override;

private:
    void search();
    void retranslate();

    ToolHost *m_host;
    QLineEdit *m_query;
    QLineEdit *m_folder;
    QCheckBox *m_case;
    QCheckBox *m_regex;
    QPushButton *m_go;
    QLabel *m_status;
    QTreeWidget *m_results;
    int m_gen = 0;
    bool m_running = false;
};
