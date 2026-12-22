#include "localbackend.h"
#include <QElapsedTimer>
#include <QDateTime>

#include <QProcess>
#include <QProcessEnvironment>

#include <QDir>
#include <QFile>
#include <QFileInfo>

bool LocalBackend::connectToPath(const QString &rootPath)
{
    QFileInfo info(rootPath);
    if (!info.exists() || !info.isDir()) {
        m_lastError = QStringLiteral("Path does not exist or is not a folder: %1").arg(rootPath);
        m_connected = false;
        return false;
    }
    m_connected = true;
    return true;
}

bool LocalBackend::listDir(const QString &path, QVector<FileEntry> &out)
{
    out.clear();
    QDir dir(path);
    if (!dir.exists()) {
        m_lastError = QStringLiteral("Folder not found: %1").arg(path);
        return false;
    }

    const auto entries = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                            QDir::DirsFirst | QDir::Name);
    for (const auto &e : entries) {
        FileEntry fe;
        fe.name = e.fileName();
        fe.isDir = e.isDir();
        fe.size = e.isFile() ? e.size() : 0;
        out.push_back(fe);
    }
    return true;
}

bool LocalBackend::downloadFile(const QString &remotePath, const QString &localPath,
                                 const ProgressCallback &onProgress, const CancelCallback &)
{
    // MainWindow для LocalBackend это на практике не вызывает (isDirectAccess() == true,
    // файл редактируется прямо на месте), но реализуем корректно для полноты интерфейса.
    if (QFile::exists(localPath))
        QFile::remove(localPath);
    bool ok = QFile::copy(remotePath, localPath);
    if (!ok)
        m_lastError = QStringLiteral("Failed to copy %1").arg(remotePath);
    else if (onProgress)
        onProgress(QFileInfo(remotePath).size());
    return ok;
}

bool LocalBackend::uploadFile(const QString &localPath, const QString &remotePath,
                               const ProgressCallback &onProgress, const CancelCallback &)
{
    if (QFile::exists(remotePath))
        QFile::remove(remotePath);
    bool ok = QFile::copy(localPath, remotePath);
    if (!ok)
        m_lastError = QStringLiteral("Failed to write %1").arg(remotePath);
    else if (onProgress)
        onProgress(QFileInfo(localPath).size());
    return ok;
}

bool LocalBackend::createEmptyFile(const QString &path)
{
    QFile f(path);
    if (f.exists()) {
        m_lastError = "File already exists";
        return false;
    }
    if (!f.open(QIODevice::WriteOnly)) {
        m_lastError = QStringLiteral("Failed to create %1").arg(path);
        return false;
    }
    f.close();
    return true;
}

bool LocalBackend::removeFile(const QString &path)
{
    if (!QFile::remove(path)) {
        m_lastError = QStringLiteral("Failed to delete %1").arg(path);
        return false;
    }
    return true;
}

bool LocalBackend::createDir(const QString &path)
{
    if (!QDir().mkpath(path)) {
        m_lastError = QStringLiteral("Failed to create folder %1").arg(path);
        return false;
    }
    return true;
}

bool LocalBackend::removeDirRecursive(const QString &path)
{
    QDir dir(path);
    if (!dir.removeRecursively()) {
        m_lastError = QStringLiteral("Failed to delete folder %1").arg(path);
        return false;
    }
    return true;
}

bool LocalBackend::exec(const QString &workDir, const QString &program, const QStringList &args,
                        ExecResult &result, qint64 maxBytes)
{
    result = ExecResult();

    QProcess proc;
    proc.setWorkingDirectory(workDir);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0")); // никаких запросов пароля
    proc.setProcessEnvironment(env);
    proc.start(program, args);
    if (!proc.waitForStarted(10000)) {
        m_lastError = QStringLiteral("Cannot start \"%1\" (is it installed and in PATH?): %2")
                          .arg(program, proc.errorString());
        return false;
    }
    proc.closeWriteChannel();
    // Тайм-аут — 60 с без вывода, а не на всю команду: долгий git push/pull
    // с прогрессом не обрывается, а зависшая программа — да
    QElapsedTimer idle;
    idle.start();
    while (!proc.waitForFinished(500)) {
        if (proc.state() == QProcess::NotRunning)
            break;
        const QByteArray o = proc.readAllStandardOutput();
        const QByteArray e = proc.readAllStandardError();
        if (!o.isEmpty() || !e.isEmpty()) {
            result.out += o;
            result.err += e;
            idle.restart();
        }
        if (idle.elapsed() > 60000) {
            proc.kill();
            proc.waitForFinished(2000);
            m_lastError = QStringLiteral("\"%1\" timed out (no output for 60 s)").arg(program);
            return false;
        }
    }

    result.exitCode = proc.exitStatus() == QProcess::NormalExit ? proc.exitCode() : -1;
    result.out += proc.readAllStandardOutput();
    result.err += proc.readAllStandardError();
    if (result.out.size() > maxBytes) {
        result.out.truncate(maxBytes);
        result.truncated = true;
    }
    return true;
}

bool LocalBackend::rename(const QString &from, const QString &to)
{
    if (QFileInfo::exists(to)) {
        m_lastError = QStringLiteral("%1 already exists").arg(to);
        return false;
    }
    if (!QDir().rename(from, to)) {
        m_lastError = QStringLiteral("Failed to rename %1 to %2").arg(from, to);
        return false;
    }
    return true;
}

RemoteStat LocalBackend::stat(const QString &path)
{
    RemoteStat st;
    const QFileInfo fi(path);
    if (!fi.exists()) {
        st.notFound = true;
        m_lastError = QStringLiteral("File not found: %1").arg(path);
        return st;
    }
    st.ok = true;
    st.size = fi.size();
    st.mtimeMs = fi.lastModified().toMSecsSinceEpoch();
    return st;
}
