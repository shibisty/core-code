#include "backendproxy.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QProgressDialog>
#include <QThread>
#include <QTimer>

QPointer<QWidget> BackendProxy::s_dialogParent;

void BackendProxy::setDialogParent(QWidget *w)
{
    s_dialogParent = w;
}

BackendProxy::BackendProxy(FileBackend *real) : m_real(real)
{
    m_directAccess = real->isDirectAccess();
    m_thread = new QThread;
    m_thread->setObjectName(QStringLiteral("backend-io"));
    m_ctx = new QObject;
    m_ctx->moveToThread(m_thread);
    QObject::connect(m_thread, &QThread::finished, m_ctx, &QObject::deleteLater);
    QObject::connect(m_thread, &QThread::finished, m_thread, &QObject::deleteLater);
    m_thread->start();
    m_real->moveToThreadHook(m_thread); // сокеты Qt (FTP) должны жить там, где ими пользуются
}

BackendProxy::~BackendProxy()
{
    m_alive->store(false); // фоновые проверки в очереди — пропустить, ответы — не доставлять
    // Не ждём: попрощаться с сервером и удалить бэкенд должен поток ввода-вывода
    // (на мёртвом соединении это может длиться секунды), потом он завершится сам.
    if (busy())
        m_real->abortOperation(); // что-то ещё выполняется — прервать
    FileBackend *real = m_real;
    QMetaObject::invokeMethod(m_ctx, [real] {
        real->disconnectBackend();
        delete real;
        QThread::currentThread()->quit();
    }, Qt::QueuedConnection);
}

bool BackendProxy::call(const QString &what, const std::function<bool()> &fn, bool quiet,
                        const CancelCallback &userCancel)
{
    ++m_depth;
    m_lastCancelled = false;
    auto done = std::make_shared<std::atomic_bool>(false);
    auto result = std::make_shared<bool>(false);
    QEventLoop loop;
    QPointer<QEventLoop> loopPtr(&loop);
    QMetaObject::invokeMethod(m_ctx, [fn, done, result, loopPtr] {
        *result = fn();
        done->store(true);
        // Разбудить ожидание в потоке окна
        QMetaObject::invokeMethod(qApp, [loopPtr] {
            if (loopPtr)
                loopPtr->wakeUp();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);

    QElapsedTimer t;
    t.start();
    QTimer tick; // будить цикл: показать окно ожидания, опросить отмену вызывающего
    tick.setInterval(100);
    QObject::connect(&tick, &QTimer::timeout, &loop, [] {});
    tick.start();

    QProgressDialog *dlg = nullptr;
    bool cancelled = false;
    while (!done->load()) {
        // Ввод пользователя — только когда открыто модальное окно (наше или
        // вызывающего): иначе он мог бы начать вторую операцию посреди первой
        const bool modal = QApplication::activeModalWidget() != nullptr;
        loop.processEvents(QEventLoop::WaitForMoreEvents
                           | (modal ? QEventLoop::AllEvents : QEventLoop::ExcludeUserInputEvents));
        if (done->load())
            break;
        if (userCancel && !cancelled && userCancel()) {
            cancelled = true;
            m_cancel->store(true);
        }
        if (!dlg && !quiet && t.elapsed() > 600 && !QApplication::activeModalWidget()) {
            dlg = new QProgressDialog(what, QApplication::translate("BackendProxy", "Cancel"), 0, 0,
                                      s_dialogParent ? s_dialogParent.data() : QApplication::activeWindow());
            dlg->setWindowTitle(QApplication::translate("BackendProxy", "Working\u2026"));
            dlg->setWindowModality(Qt::WindowModal);
            dlg->setMinimumDuration(0);
            dlg->setAutoClose(false);
            dlg->setAutoReset(false);
            dlg->setMinimumWidth(360);
            QObject::connect(dlg, &QProgressDialog::canceled, dlg, [this, &cancelled] {
                cancelled = true;
                m_cancel->store(true);
                m_real->abortOperation(); // listDir и т. п. без проверок отмены — закрыть сокет
            });
            dlg->show();
        }
        if (dlg && !cancelled)
            dlg->setLabelText(QStringLiteral("%1  (%2 s)").arg(what).arg(t.elapsed() / 1000));
    }
    if (dlg) {
        dlg->disconnect();
        dlg->close();
        dlg->deleteLater();
    }
    m_cancel->store(false);
    m_lastError = m_real->lastError();
    m_lastCancelled = cancelled;
    if (cancelled && !*result)
        m_lastError = QApplication::translate("BackendProxy", "Cancelled");
    --m_depth;
    return *result;
}

bool BackendProxy::isConnected() const
{
    return m_real->isConnected(); // только флаги: безопасно без очереди
}

bool BackendProxy::isDirectAccess() const
{
    return m_directAccess;
}

bool BackendProxy::keepAlive()
{
    if (busy())
        return true; // идёт операция — соединение и так проверяется
    return call(QString(), [this] { return m_real->keepAlive(); }, true);
}

void BackendProxy::disconnectBackend()
{
    call(QApplication::translate("BackendProxy", "Disconnecting\u2026"), [this] {
        m_real->disconnectBackend();
        return true;
    });
}

static QString nameOf(const QString &path)
{
    const QString n = QFileInfo(path).fileName();
    return n.isEmpty() ? path : n;
}

bool BackendProxy::listDir(const QString &path, QVector<FileEntry> &out)
{
    QVector<FileEntry> result;
    const bool ok = call(QApplication::translate("BackendProxy", "Reading folder %1\u2026").arg(path),
                         [this, path, &result] { return m_real->listDir(path, result); });
    out = result;
    return ok;
}

// Колбэки вызывающего кода трогают виджеты — в поток ввода-вывода их не пускаем:
// прогресс отправляем в поток окна, а отмену поток читает из флага
bool BackendProxy::downloadFile(const QString &remotePath, const QString &localPath,
                                const ProgressCallback &progress, const CancelCallback &cancel)
{
    auto flag = m_cancel;
    QObject *ui = qApp;
    ProgressCallback p;
    if (progress)
        p = [progress, ui](qint64 n) { QMetaObject::invokeMethod(ui, [progress, n] { progress(n); }, Qt::QueuedConnection); };
    CancelCallback c = [flag] { return flag->load(); };
    return call(QApplication::translate("BackendProxy", "Downloading %1\u2026").arg(nameOf(remotePath)),
                [this, remotePath, localPath, p, c] { return m_real->downloadFile(remotePath, localPath, p, c); },
                false, cancel);
}

bool BackendProxy::uploadFile(const QString &localPath, const QString &remotePath,
                              const ProgressCallback &progress, const CancelCallback &cancel)
{
    auto flag = m_cancel;
    QObject *ui = qApp;
    ProgressCallback p;
    if (progress)
        p = [progress, ui](qint64 n) { QMetaObject::invokeMethod(ui, [progress, n] { progress(n); }, Qt::QueuedConnection); };
    CancelCallback c = [flag] { return flag->load(); };
    return call(QApplication::translate("BackendProxy", "Uploading %1\u2026").arg(nameOf(remotePath)),
                [this, remotePath, localPath, p, c] { return m_real->uploadFile(localPath, remotePath, p, c); },
                false, cancel);
}

bool BackendProxy::createEmptyFile(const QString &path)
{
    return call(QApplication::translate("BackendProxy", "Creating %1\u2026").arg(nameOf(path)),
                [this, path] { return m_real->createEmptyFile(path); });
}

bool BackendProxy::removeFile(const QString &path)
{
    return call(QApplication::translate("BackendProxy", "Deleting %1\u2026").arg(nameOf(path)),
                [this, path] { return m_real->removeFile(path); });
}

bool BackendProxy::createDir(const QString &path)
{
    return call(QApplication::translate("BackendProxy", "Creating folder %1\u2026").arg(nameOf(path)),
                [this, path] { return m_real->createDir(path); });
}

bool BackendProxy::removeDirRecursive(const QString &path)
{
    return call(QApplication::translate("BackendProxy", "Deleting folder %1\u2026").arg(nameOf(path)),
                [this, path] { return m_real->removeDirRecursive(path); });
}

bool BackendProxy::rename(const QString &from, const QString &to)
{
    return call(QApplication::translate("BackendProxy", "Renaming %1\u2026").arg(nameOf(from)),
                [this, from, to] { return m_real->rename(from, to); });
}

RemoteStat BackendProxy::stat(const QString &path)
{
    RemoteStat st;
    call(QApplication::translate("BackendProxy", "Checking %1\u2026").arg(nameOf(path)),
         [this, path, &st] {
             st = m_real->stat(path);
             return st.ok;
         });
    return st;
}

void BackendProxy::statAsync(const QString &path, std::function<void(const RemoteStat &)> done)
{
    FileBackend *real = m_real;
    auto alive = m_alive;
    QMetaObject::invokeMethod(m_ctx, [real, path, done, alive] {
        if (!alive->load())
            return;
        const RemoteStat st = real->stat(path);
        QMetaObject::invokeMethod(qApp, [st, done, alive] {
            if (alive->load())
                done(st);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}
