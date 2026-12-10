#include "connectionmanager.h"
#include "profileeditordialog.h"
#include "backendregistry.h"

#include <QListWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QMessageBox>
#include <QDialogButtonBox>

static QString typeLabel(const QString &typeId)
{
    if (const BackendTypeInfo *info = BackendRegistry::instance().find(typeId))
        return info->displayName;
    return typeId; // неизвестный тип (например, из будущей версии) — покажем как есть
}

ConnectionManager::ConnectionManager(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Connections"));
    setMinimumSize(480, 360);

    m_list = new QListWidget(this);
    connect(m_list, &QListWidget::itemDoubleClicked, this, &ConnectionManager::onConnectSelected);

    auto *newBtn = new QPushButton(tr("New..."), this);
    auto *editBtn = new QPushButton(tr("Edit..."), this);
    auto *deleteBtn = new QPushButton(tr("Delete"), this);
    auto *connectBtn = new QPushButton(tr("Connect"), this);
    connectBtn->setDefault(true);

    connect(newBtn, &QPushButton::clicked, this, &ConnectionManager::onNew);
    connect(editBtn, &QPushButton::clicked, this, &ConnectionManager::onEdit);
    connect(deleteBtn, &QPushButton::clicked, this, &ConnectionManager::onDelete);
    connect(connectBtn, &QPushButton::clicked, this, &ConnectionManager::onConnectSelected);

    auto *btnRow = new QHBoxLayout;
    btnRow->addWidget(newBtn);
    btnRow->addWidget(editBtn);
    btnRow->addWidget(deleteBtn);
    btnRow->addStretch();
    btnRow->addWidget(connectBtn);

    auto *closeBox = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(closeBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_list);
    layout->addLayout(btnRow);
    layout->addWidget(closeBox);

    refreshList();
}

ConnectionManager::~ConnectionManager()
{
    delete m_resultBackend; // если takeBackend() не вызывался — не оставляем висящий объект
}

void ConnectionManager::refreshList()
{
    m_profiles = ConnectionStore::loadAll();
    m_list->clear();
    for (const auto &p : m_profiles)
        m_list->addItem(QStringLiteral("%1  —  %2").arg(p.name, typeLabel(p.type)));
}

void ConnectionManager::onNew()
{
    ProfileEditorDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_profiles.push_back(dlg.profile());
    ConnectionStore::saveAll(m_profiles);
    refreshList();
}

void ConnectionManager::onEdit()
{
    int idx = m_list->currentRow();
    if (idx < 0 || idx >= m_profiles.size())
        return;
    ProfileEditorDialog dlg(this);
    dlg.setProfile(m_profiles[idx]);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const QString keepId = m_profiles[idx].id; // диалог создаёт профиль заново — id сохраняем
    m_profiles[idx] = dlg.profile();
    m_profiles[idx].id = keepId;
    ConnectionStore::saveAll(m_profiles);
    refreshList();
}

void ConnectionManager::onDelete()
{
    int idx = m_list->currentRow();
    if (idx < 0 || idx >= m_profiles.size())
        return;
    auto btn = QMessageBox::question(this, tr("Confirm"),
        tr("Delete connection \"%1\"?").arg(m_profiles[idx].name));
    if (btn != QMessageBox::Yes)
        return;
    m_profiles.removeAt(idx);
    ConnectionStore::saveAll(m_profiles);
    refreshList();
}

void ConnectionManager::onConnectSelected()
{
    int idx = m_list->currentRow();
    if (idx < 0 || idx >= m_profiles.size()) {
        QMessageBox::information(this, tr("Connections"), tr("Select a connection first, or create a new one."));
        return;
    }
    const ConnectionProfile &p = m_profiles[idx];

    setEnabled(false); // на время попытки подключения (может занять пару секунд)

    QString error;
    FileBackend *backend = BackendRegistry::instance().createAndConnect(p, &error);
    setEnabled(true);

    if (!backend) {
        QMessageBox::critical(this, tr("Connection Error"), error);
        return;
    }

    m_resultBackend = backend;
    m_resultRoot = p.remoteDir.isEmpty() ? "/" : p.remoteDir;
    m_resultDisplayName = p.name;
    m_resultProfile = p;
    accept();
}

FileBackend *ConnectionManager::takeBackend()
{
    FileBackend *b = m_resultBackend;
    m_resultBackend = nullptr;
    return b;
}
