#pragma once

#include <QDialog>

// Сравнение версии на сервере с открытой во вкладке: унифицированный diff
// и выбор — взять версию с сервера, оставить свою или просто закрыть.
class DiffDialog : public QDialog
{
    Q_OBJECT
public:
    enum Choice { Close, UseServer, KeepMine };

    DiffDialog(const QString &title, const QString &diff, bool offerChoices, QWidget *parent = nullptr);
    Choice choice() const { return m_choice; }

private:
    Choice m_choice = Close;
};
