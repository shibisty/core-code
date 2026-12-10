#include "secretstore.h"

#ifdef Q_OS_WIN

#include <windows.h>
#include <wincred.h>

static QString targetFor(const QString &key)
{
    return QStringLiteral("SshEditor/") + key;
}

bool SecretStore::isAvailable() { return true; }
QString SecretStore::backendName() { return QStringLiteral("Windows Credential Manager"); }

bool SecretStore::set(const QString &key, const QString &value)
{
    if (value.isEmpty())
        return remove(key);

    const QByteArray blob = value.toUtf8();
    if (blob.size() > 2560) // CRED_MAX_CREDENTIAL_BLOB_SIZE
        return false;

    std::wstring target = targetFor(key).toStdWString();
    std::wstring user = L"SshEditor";

    CREDENTIALW cred = {};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(target.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(blob.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(blob.constData()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName = const_cast<LPWSTR>(user.c_str());
    return CredWriteW(&cred, 0) != FALSE;
}

QString SecretStore::get(const QString &key, bool *found)
{
    if (found)
        *found = false;
    std::wstring target = targetFor(key).toStdWString();
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &cred) || !cred)
        return QString();
    const QString value = QString::fromUtf8(reinterpret_cast<const char *>(cred->CredentialBlob),
                                            static_cast<int>(cred->CredentialBlobSize));
    CredFree(cred);
    if (found)
        *found = true;
    return value;
}

bool SecretStore::remove(const QString &key)
{
    std::wstring target = targetFor(key).toStdWString();
    if (CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0))
        return true;
    return GetLastError() == ERROR_NOT_FOUND; // нечего удалять — тоже успех
}

#elif defined(HAVE_QTKEYCHAIN)

#include <qt6keychain/keychain.h>
#include <QEventLoop>

static const char *kService = "SshEditor";

// QtKeychain асинхронный; для простоты ждём завершения во вложенном цикле.
template <class Job>
static bool runJob(Job &job)
{
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    return job.error() == QKeychain::NoError;
}

bool SecretStore::isAvailable() { return true; }
QString SecretStore::backendName() { return QStringLiteral("QtKeychain"); }

bool SecretStore::set(const QString &key, const QString &value)
{
    if (value.isEmpty())
        return remove(key);
    QKeychain::WritePasswordJob job(QString::fromLatin1(kService));
    job.setAutoDelete(false);
    job.setKey(key);
    job.setTextData(value);
    return runJob(job);
}

QString SecretStore::get(const QString &key, bool *found)
{
    QKeychain::ReadPasswordJob job(QString::fromLatin1(kService));
    job.setAutoDelete(false);
    job.setKey(key);
    const bool ok = runJob(job);
    if (found)
        *found = ok;
    return ok ? job.textData() : QString();
}

bool SecretStore::remove(const QString &key)
{
    QKeychain::DeletePasswordJob job(QString::fromLatin1(kService));
    job.setAutoDelete(false);
    job.setKey(key);
    runJob(job);
    return true;
}

#else

bool SecretStore::isAvailable() { return false; }
QString SecretStore::backendName() { return QStringLiteral("none"); }
bool SecretStore::set(const QString &, const QString &) { return false; }
QString SecretStore::get(const QString &, bool *found) { if (found) *found = false; return QString(); }
bool SecretStore::remove(const QString &) { return true; }

#endif
