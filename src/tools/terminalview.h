#pragma once

#include "toolview.h"

class TerminalWidget;
class ShellSession;

// Вкладка-терминал на эмуляторе из Проводника 2 (ConPTY, VT100/xterm:
// цвета, курсор, vim/htop, выделение). Виды:
//   Cmd, PowerShell — локальная оболочка Windows, при желании от администратора
//   Shell           — локальная оболочка Linux/macOS ($SHELL)
//                     (через UAC и повышенный процесс-посредник);
//   Ssh             — оболочка на сервере текущего SSH-подключения (своё
//                     соединение, остальные инструменты его не касаются).
// Можно открыть сколько угодно терминалов.
class TerminalView : public ToolView
{
    Q_OBJECT
public:
    enum Kind { Cmd, PowerShell, Shell, Ssh }; // Shell — $SHELL на Linux/macOS

    TerminalView(ToolHost *host, Kind kind, bool elevated, QWidget *parent = nullptr);
    ~TerminalView() override;

    QString toolId() const override { return QStringLiteral("terminal"); }
    QString toolTitle() const override;
    void connectionReset() override;
    void connectionRestored() override;
    void applyZoom(double factor) override;

    static QString titleFor(Kind kind, bool elevated);

protected:
    void showEvent(QShowEvent *e) override;

private:
    void startLocal();
    void startSsh();
    void note(const QString &text, int color = 90); // служебная строка в окне терминала

    ToolHost *m_host;
    Kind m_kind;
    bool m_elevated;
    TerminalWidget *m_term;
    ShellSession *m_session = nullptr;
};
