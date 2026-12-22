#pragma once

#include <QDialog>
#include "connectionprofile.h"
#include "filebackend.h"

class QListWidget;
class QLabel;
class QProgressBar;
class QPushButton;
class QDialogButtonBox;
class QTimer;
class ConnectTask;

// Диалог со списком сохранённых профилей подключения: создание/редактирование/
// удаление профилей и собственно подключение по выбранному. После успешного
// подключения exec() возвращает QDialog::Accepted, а takeBackend() отдаёт
// готовый, уже подключённый бэкенд вызывающему коду.
//
// Само подключение (BackendRegistry::createAndConnect) не знает заранее о
// типах — новый тип коннектора подключается через это окно автоматически,
// как только зарегистрирован в BackendRegistry.
class ConnectionManager : public QDialog
{
    Q_OBJECT
public:
    explicit ConnectionManager(QWidget *parent = nullptr);
    ~ConnectionManager() override;

    // Владение переходит вызывающему; после takeBackend() ConnectionManager
    // больше не удаляет объект в своём деструкторе. Валидно только если
    // exec() вернул QDialog::Accepted.
    FileBackend *takeBackend();
    QString rootPath() const { return m_resultRoot; }
    QString displayName() const { return m_resultDisplayName; }
    ConnectionProfile resultProfile() const { return m_resultProfile; } // для реконнекта после разрыва соединения

signals:
    // Для индикатора в окне: подключение идёт (этапы), закончилось
    void connectStarted(const ConnectionProfile &profile);
    void connectStage(const QString &text);
    void connectEnded(bool ok);

protected:
    void reject() override; // во время подключения — отменить его, а не закрыть окно

private slots:
    void onNew();
    void onEdit();
    void onDelete();
    void onConnectSelected();

private:
    void refreshList();
    void setBusy(bool busy);
    void onConnectFinished(FileBackend *backend, const QString &error);
    void updateProgressText();

    ConnectTask *m_task = nullptr;
    QWidget *m_progressRow;
    QProgressBar *m_progressBar;
    QLabel *m_progressLabel;
    QLabel *m_errorLabel;
    QPushButton *m_connectBtn;
    QList<QWidget *> m_lockWhileBusy;
    QDialogButtonBox *m_closeBox;
    QTimer *m_tick;

    QListWidget *m_list;
    QVector<ConnectionProfile> m_profiles;

    FileBackend *m_resultBackend = nullptr;
    QString m_resultRoot;
    QString m_resultDisplayName;
    ConnectionProfile m_resultProfile;
};
