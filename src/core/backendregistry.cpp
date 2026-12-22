#include "backendregistry.h"

BackendRegistry &BackendRegistry::instance()
{
    static BackendRegistry reg;
    return reg;
}

void BackendRegistry::registerType(const QString &id, const QString &displayName,
                                    std::function<FileBackend *()> factory)
{
    // Повторная регистрация того же id (например, при горячей перезагрузке
    // плагинов в будущем) — просто заменяет существующую запись.
    for (auto &t : m_types) {
        if (t.id == id) {
            t.displayName = displayName;
            t.create = std::move(factory);
            return;
        }
    }
    m_types.push_back({id, displayName, std::move(factory)});
}

const BackendTypeInfo *BackendRegistry::find(const QString &id) const
{
    for (const auto &t : m_types) {
        if (t.id == id)
            return &t;
    }
    return nullptr;
}

FileBackend *BackendRegistry::createAndConnect(const ConnectionProfile &profile, QString *errorOut) const
{
    return createAndConnect(profile, errorOut, {}, {});
}

FileBackend *BackendRegistry::createAndConnect(const ConnectionProfile &profile, QString *errorOut,
                                               FileBackend::StageCallback stage,
                                               std::shared_ptr<std::atomic_bool> cancel) const
{
    const BackendTypeInfo *info = find(profile.type);
    if (!info) {
        if (errorOut)
            *errorOut = QStringLiteral("Unknown connection type: %1").arg(profile.type);
        return nullptr;
    }

    FileBackend *backend = info->create();
    backend->setStageCallback(stage);
    backend->setCancelFlag(cancel);
    const bool ok = backend->connectUsingProfile(profile);
    backend->setStageCallback({}); // после подключения этапы больше не нужны
    backend->setCancelFlag({});
    if (!ok) {
        if (errorOut)
            *errorOut = backend->lastError();
        delete backend;
        return nullptr;
    }
    return backend;
}

#include "commandexecutor.h"
CommandExecutor *executorOf(FileBackend *backend)
{
    return dynamic_cast<CommandExecutor *>(backend);
}
