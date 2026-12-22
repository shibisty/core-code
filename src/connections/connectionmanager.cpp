#include "connectionmanager.h"
#include "profileeditordialog.h"
#include "backendregistry.h"

#include "connecttask.h"
#include <QLabel>
#include <QProgressBar>
#include <QTimer>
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
    m_connectBtn = connectBtn;
    m_lockWhileBusy = {m_list, newBtn, editBtn, deleteBtn, connectBtn};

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
    m_closeBox = closeBox;

    // Ход подключения: занятая полоса, этап и секунды; окно при этом отвечает
    m_progressRow = new QWidget(this);
    auto *pl = new QVBoxLayout(m_progressRow);
    pl->setContentsMargins(0, 0, 0, 0);
    m_progressLabel = new QLabel(m_progressRow);
    m_progressLabel->setWordWrap(true);
    m_progressBar = new QProgressBar(m_progressRow);
    m_progressBar->setRange(0, 0);
    m_progressBar->setTextVisible(false);
    m_progressBar->setMaximumHeight(8);
    pl->addWidget(m_progressLabel);
    pl->addWidget(m_progressBar);
    m_progressRow->hide();

    m_errorLabel = new QLabel(this);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_errorLabel->setStyleSheet(QStringLiteral("color:#d13438;"));
    m_errorLabel->hide();

    m_tick = new QTimer(this);
    m_tick->setInterval(500);
    connect(m_tick, &QTimer::timeout, this, &ConnectionManager::updateProgressText);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_list);
    layout->addLayout(btnRow);
    layout->addWidget(m_progressRow);
    layout->addWidget(m_errorLabel);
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
    if (m_task)
        return; // уже подключаемся
    int idx = m_list->currentRow();
    if (idx < 0 || idx >= m_profiles.size()) {
        QMessageBox::information(this, tr("Connections"), tr("Select a connection first, or create a new one."));
        return;
    }
    const ConnectionProfile p = m_profiles[idx];

    m_errorLabel->hide();
    m_task = new ConnectTask(p, this);
    connect(m_task, &ConnectTask::stage, this, [this](const QString &text) {
        updateProgressText();
        emit connectStage(text);
    });
    connect(m_task, &ConnectTask::finished, this, &ConnectionManager::onConnectFinished);
    setBusy(true);
    emit connectStarted(p);
    m_task->start();
    updateProgressText();
}

void ConnectionManager::updateProgressText()
{
    if (!m_task)
        return;
    const qint64 sec = m_task->elapsedMs() / 1000;
    QString text = tr("Connecting to \u201c%1\u201d\u2026").arg(m_task->profile().name);
    if (!m_task->currentStage().isEmpty())
        text += QStringLiteral("\n") + m_task->currentStage();
    if (sec >= 2)
        text += QStringLiteral("  (%1 s)").arg(sec);
    m_progressLabel->setText(text);
}

void ConnectionManager::setBusy(bool busy)
{
    for (QWidget *w : std::as_const(m_lockWhileBusy))
        w->setEnabled(!busy);
    m_progressRow->setVisible(busy);
    if (QPushButton *b = m_closeBox->button(QDialogButtonBox::Close))
        b->setText(busy ? tr("Cancel") : tr("Close"));
    if (busy)
        m_tick->start();
    else
        m_tick->stop();
}

void ConnectionManager::onConnectFinished(FileBackend *backend, const QString &error)
{
    const ConnectionProfile p = m_task->profile();
    m_task->deleteLater();
    m_task = nullptr;
    setBusy(false);
    emit connectEnded(backend != nullptr);

    if (!backend) {
        m_errorLabel->setText(tr("Cannot connect to \u201c%1\u201d: %2").arg(p.name, error));
        m_errorLabel->show();
        m_list->setFocus();
        return;
    }

    m_resultBackend = backend;
    m_resultRoot = p.remoteDir.isEmpty() ? "/" : p.remoteDir;
    m_resultDisplayName = p.name;
    m_resultProfile = p;
    accept();
}

void ConnectionManager::reject()
{
    if (m_task) { // первое нажатие Cancel/Esc отменяет подключение, окно остаётся
        m_task->cancel();
        m_task->deleteLater();
        m_task = nullptr;
        setBusy(false);
        emit connectEnded(false);
        m_errorLabel->setText(tr("Connecting was cancelled."));
        m_errorLabel->show();
        return;
    }
    QDialog::reject();
}

FileBackend *ConnectionManager::takeBackend()
{
    FileBackend *b = m_resultBackend;
    m_resultBackend = nullptr;
    return b;
}
