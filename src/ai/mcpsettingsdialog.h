#pragma once

#include <QDialog>
#include <QVector>
#include "mcpclient.h"

class QLabel;
class QListWidget;
class QPushButton;

// Список MCP-серверов для чата: добавить, изменить, включить/выключить,
// перезапустить, импортировать из claude_desktop_config.json / .mcp.json.
class McpSettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit McpSettingsDialog(QWidget *parent = nullptr);

private:
    void refresh();
    void showDetails();
    void addServer();
    void editServer();
    void removeServer();
    void importJson();
    void saveAndReload();
    int currentIndex() const;
    McpClient *clientFor(const QString &id) const;

    QVector<McpServerConfig> m_servers;
    QListWidget *m_list;
    QLabel *m_details;
    QPushButton *m_edit;
    QPushButton *m_remove;
    QPushButton *m_restart;
    bool m_updating = false;
};

// Форма одного сервера
class McpServerDialog : public QDialog
{
    Q_OBJECT
public:
    explicit McpServerDialog(const McpServerConfig &cfg, QWidget *parent = nullptr);
    McpServerConfig config() const;

private:
    McpServerConfig m_cfg;
    class QLineEdit *m_name;
    class QComboBox *m_transport;
    class QLineEdit *m_command;
    class QLineEdit *m_cwd;
    class QPlainTextEdit *m_env;
    class QLineEdit *m_url;
    class QLineEdit *m_token;
    class QStackedWidget *m_pages;
};
