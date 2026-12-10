#pragma once

#include <QDialog>
#include <QHash>
#include "connectionprofile.h"

class QLineEdit;
class QSpinBox;
class QRadioButton;
class QPushButton;
class QComboBox;
class QStackedWidget;

// Диалог создания/редактирования одного профиля подключения. Список типов
// в выпадающем списке берётся из BackendRegistry — сам список не хардкодит
// типы. НО: набор полей формы (страницы QStackedWidget) для каждого типа
// по-прежнему нужно добавлять руками — полностью автогенерируемая форма
// по единой схеме полей (что подошло бы для S3/Git в будущем) — следующий
// шаг, пока не реализован. Чтобы добавить страницу для нового типа:
//   1. Добавьте новую страницу в buildUi() (по образцу SSH/FTP страниц).
//   2. Добавьте её в m_pageIndexByType.
//   3. Дополните setProfile()/profile() чтением/записью полей этой страницы.
class ProfileEditorDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ProfileEditorDialog(QWidget *parent = nullptr);

    void setProfile(const ConnectionProfile &p); // для редактирования существующего профиля
    ConnectionProfile profile() const;

private slots:
    void onTypeChanged(int index);
    void browseLocalFolder();
    void browseKeyFile();
    void updateSshAuthMode();

private:
    void buildUi();

    QLineEdit *m_name;
    QComboBox *m_typeCombo;
    QStackedWidget *m_stack;
    QHash<QString, int> m_pageIndexByType; // "local"->0, "ssh"->1, "ftp"->2, ...

    // Страница "Локальная папка"
    QLineEdit *m_localPath;

    // Страница "SSH"
    QLineEdit *m_sshHost;
    QSpinBox *m_sshPort;
    QLineEdit *m_sshUser;
    QRadioButton *m_sshAuthPassword;
    QRadioButton *m_sshAuthKey;
    QLineEdit *m_sshPassword;
    QLineEdit *m_sshKeyPath;
    QPushButton *m_sshBrowseKeyBtn;
    QLineEdit *m_sshRemoteDir;

    // Страница "FTP"
    QLineEdit *m_ftpHost;
    QSpinBox *m_ftpPort;
    QLineEdit *m_ftpUser;
    QLineEdit *m_ftpPassword;
    QLineEdit *m_ftpRemoteDir;
};
