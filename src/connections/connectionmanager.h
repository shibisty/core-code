#pragma once

#include <QDialog>
#include "connectionprofile.h"
#include "filebackend.h"

class QListWidget;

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

private slots:
    void onNew();
    void onEdit();
    void onDelete();
    void onConnectSelected();

private:
    void refreshList();

    QListWidget *m_list;
    QVector<ConnectionProfile> m_profiles;

    FileBackend *m_resultBackend = nullptr;
    QString m_resultRoot;
    QString m_resultDisplayName;
    ConnectionProfile m_resultProfile;
};
