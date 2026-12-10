#include "profileeditordialog.h"
#include "backendregistry.h"

#include <QFormLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QSpinBox>
#include <QRadioButton>
#include <QPushButton>
#include <QComboBox>
#include <QStackedWidget>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QDir>
#include <QLabel>

ProfileEditorDialog::ProfileEditorDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Connection Profile"));
    setMinimumWidth(460);
    buildUi();
}

void ProfileEditorDialog::buildUi()
{
    m_name = new QLineEdit(this);
    m_name->setPlaceholderText(tr("e.g. My Server"));

    m_typeCombo = new QComboBox(this);

    // ---------------- Страница: локальная папка ----------------
    auto *localPage = new QWidget(this);
    m_localPath = new QLineEdit(localPage);
    m_localPath->setPlaceholderText("C:/Users/you/project or /home/you/project");
    auto *browseLocalBtn = new QPushButton(tr("Browse..."), localPage);
    connect(browseLocalBtn, &QPushButton::clicked, this, &ProfileEditorDialog::browseLocalFolder);
    auto *localRow = new QHBoxLayout;
    localRow->addWidget(m_localPath);
    localRow->addWidget(browseLocalBtn);
    auto *localForm = new QFormLayout;
    localForm->addRow(tr("Folder:"), localRow);
    localPage->setLayout(localForm);

    // ---------------- Страница: SSH ----------------
    auto *sshPage = new QWidget(this);
    m_sshHost = new QLineEdit(sshPage);
    m_sshHost->setPlaceholderText("example.com or 192.168.1.10");
    m_sshPort = new QSpinBox(sshPage);
    m_sshPort->setRange(1, 65535);
    m_sshPort->setValue(22);
    m_sshUser = new QLineEdit(sshPage);
    m_sshUser->setPlaceholderText("root");
    m_sshAuthPassword = new QRadioButton(tr("Password"), sshPage);
    m_sshAuthKey = new QRadioButton(tr("Private Key"), sshPage);
    m_sshAuthPassword->setChecked(true);
    m_sshPassword = new QLineEdit(sshPage);
    m_sshPassword->setEchoMode(QLineEdit::Password);
    m_sshPassword->setPlaceholderText(tr("Password (or passphrase for the key)"));
    m_sshKeyPath = new QLineEdit(sshPage);
    m_sshKeyPath->setPlaceholderText("~/.ssh/id_rsa");
    m_sshKeyPath->setEnabled(false);
    m_sshBrowseKeyBtn = new QPushButton(tr("Browse..."), sshPage);
    m_sshBrowseKeyBtn->setEnabled(false);
    m_sshRemoteDir = new QLineEdit(sshPage);
    m_sshRemoteDir->setText("/home");

    auto *sshKeyRow = new QHBoxLayout;
    sshKeyRow->addWidget(m_sshKeyPath);
    sshKeyRow->addWidget(m_sshBrowseKeyBtn);
    auto *sshAuthRow = new QHBoxLayout;
    sshAuthRow->addWidget(m_sshAuthPassword);
    sshAuthRow->addWidget(m_sshAuthKey);

    auto *sshForm = new QFormLayout;
    sshForm->addRow(tr("Host:"), m_sshHost);
    sshForm->addRow(tr("Port:"), m_sshPort);
    sshForm->addRow(tr("Username:"), m_sshUser);
    sshForm->addRow(tr("Login method:"), sshAuthRow);
    sshForm->addRow(tr("Password / passphrase:"), m_sshPassword);
    sshForm->addRow(tr("Key file:"), sshKeyRow);
    sshForm->addRow(tr("Directory:"), m_sshRemoteDir);
    sshPage->setLayout(sshForm);

    connect(m_sshAuthPassword, &QRadioButton::toggled, this, &ProfileEditorDialog::updateSshAuthMode);
    connect(m_sshBrowseKeyBtn, &QPushButton::clicked, this, &ProfileEditorDialog::browseKeyFile);

    // ---------------- Страница: FTP ----------------
    auto *ftpPage = new QWidget(this);
    m_ftpHost = new QLineEdit(ftpPage);
    m_ftpHost->setPlaceholderText("ftp.example.com");
    m_ftpPort = new QSpinBox(ftpPage);
    m_ftpPort->setRange(1, 65535);
    m_ftpPort->setValue(21);
    m_ftpUser = new QLineEdit(ftpPage);
    m_ftpPassword = new QLineEdit(ftpPage);
    m_ftpPassword->setEchoMode(QLineEdit::Password);
    m_ftpRemoteDir = new QLineEdit(ftpPage);
    m_ftpRemoteDir->setText("/");

    auto *ftpForm = new QFormLayout;
    ftpForm->addRow(tr("Host:"), m_ftpHost);
    ftpForm->addRow(tr("Port:"), m_ftpPort);
    ftpForm->addRow(tr("Username:"), m_ftpUser);
    ftpForm->addRow(tr("Password:"), m_ftpPassword);
    ftpForm->addRow(tr("Directory:"), m_ftpRemoteDir);
    ftpPage->setLayout(ftpForm);

    // ---------------- Общая сборка ----------------
    m_stack = new QStackedWidget(this);

    // Порядок страниц фиксирован под три встроенных типа; для нового типа
    // подключения (кроме тех, что уже есть) потребуется своя страница —
    // см. комментарий в заголовке.
    m_pageIndexByType["local"] = m_stack->addWidget(localPage);
    m_pageIndexByType["ssh"] = m_stack->addWidget(sshPage);
    m_pageIndexByType["ftp"] = m_stack->addWidget(ftpPage);

    // Список типов в выпадающем списке — из реестра, а не хардкод.
    for (const auto &info : BackendRegistry::instance().allTypes())
        m_typeCombo->addItem(info.displayName, info.id);

    int sshIdx = m_typeCombo->findData("ssh");
    m_typeCombo->setCurrentIndex(sshIdx >= 0 ? sshIdx : 0);
    m_stack->setCurrentIndex(m_pageIndexByType.value("ssh", 0));

    connect(m_typeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ProfileEditorDialog::onTypeChanged);

    auto *topForm = new QFormLayout;
    topForm->addRow(tr("Name:"), m_name);
    topForm->addRow(tr("Type:"), m_typeCombo);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(topForm);
    layout->addWidget(m_stack);
    layout->addWidget(buttons);
}

void ProfileEditorDialog::onTypeChanged(int index)
{
    QString typeId = m_typeCombo->itemData(index).toString();
    // Неизвестный/пока не поддержанный формой тип (будущие S3, Git и т.п.) —
    // остаёмся на текущей странице, чтобы не показывать пустой экран.
    if (m_pageIndexByType.contains(typeId))
        m_stack->setCurrentIndex(m_pageIndexByType[typeId]);
}

void ProfileEditorDialog::updateSshAuthMode()
{
    bool useKey = m_sshAuthKey->isChecked();
    m_sshKeyPath->setEnabled(useKey);
    m_sshBrowseKeyBtn->setEnabled(useKey);
}

void ProfileEditorDialog::browseLocalFolder()
{
    QString path = QFileDialog::getExistingDirectory(this, tr("Select Folder"), m_localPath->text());
    if (!path.isEmpty())
        m_localPath->setText(path);
}

void ProfileEditorDialog::browseKeyFile()
{
    QString path = QFileDialog::getOpenFileName(this, tr("Select Private Key"), QDir::homePath() + "/.ssh");
    if (!path.isEmpty())
        m_sshKeyPath->setText(path);
}

void ProfileEditorDialog::setProfile(const ConnectionProfile &p)
{
    m_name->setText(p.name);

    int idx = m_typeCombo->findData(p.type);
    m_typeCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    if (m_pageIndexByType.contains(p.type))
        m_stack->setCurrentIndex(m_pageIndexByType[p.type]);

    if (p.type == "local") {
        m_localPath->setText(p.remoteDir);
    } else if (p.type == "ssh") {
        m_sshHost->setText(p.host);
        m_sshPort->setValue(p.port > 0 ? p.port : 22);
        m_sshUser->setText(p.user);
        m_sshPassword->setText(p.password);
        m_sshRemoteDir->setText(p.remoteDir.isEmpty() ? "/home" : p.remoteDir);
        if (!p.keyPath.isEmpty()) {
            m_sshAuthKey->setChecked(true);
            m_sshKeyPath->setText(p.keyPath);
        } else {
            m_sshAuthPassword->setChecked(true);
        }
        updateSshAuthMode();
    } else if (p.type == "ftp") {
        m_ftpHost->setText(p.host);
        m_ftpPort->setValue(p.port > 0 ? p.port : 21);
        m_ftpUser->setText(p.user);
        m_ftpPassword->setText(p.password);
        m_ftpRemoteDir->setText(p.remoteDir.isEmpty() ? "/" : p.remoteDir);
    }
}

ConnectionProfile ProfileEditorDialog::profile() const
{
    ConnectionProfile p;
    p.name = m_name->text().trimmed();
    p.type = m_typeCombo->currentData().toString();

    if (p.type == "local") {
        p.remoteDir = m_localPath->text().trimmed();
        if (p.name.isEmpty())
            p.name = p.remoteDir;
    } else if (p.type == "ssh") {
        p.host = m_sshHost->text().trimmed();
        p.port = m_sshPort->value();
        p.user = m_sshUser->text().trimmed();
        p.password = m_sshPassword->text();
        p.keyPath = m_sshAuthKey->isChecked() ? m_sshKeyPath->text().trimmed() : QString();
        p.remoteDir = m_sshRemoteDir->text().trimmed();
        if (p.remoteDir.isEmpty())
            p.remoteDir = "/";
        if (p.name.isEmpty())
            p.name = QStringLiteral("%1@%2").arg(p.user, p.host);
    } else if (p.type == "ftp") {
        p.host = m_ftpHost->text().trimmed();
        p.port = m_ftpPort->value();
        p.user = m_ftpUser->text().trimmed();
        p.password = m_ftpPassword->text();
        p.remoteDir = m_ftpRemoteDir->text().trimmed();
        if (p.remoteDir.isEmpty())
            p.remoteDir = "/";
        if (p.name.isEmpty())
            p.name = QStringLiteral("%1@%2 (FTP)").arg(p.user, p.host);
    }

    return p;
}
