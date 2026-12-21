#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QString>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

// Мелочи, которые терминал взял из Проводника 2 (i18n/uiutil).
inline QString L(const char *text) { return QString::fromUtf8(text); }

// Установлено ли приложение пакетом MSIX (Microsoft Store)
inline bool isPackagedApp()
{
#ifdef Q_OS_WIN
    using Fn = LONG(WINAPI *)(UINT32 *, PWSTR);
    static const Fn fn = reinterpret_cast<Fn>(reinterpret_cast<void *>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFullName")));
    if (!fn)
        return false;
    UINT32 len = 0;
    return fn(&len, nullptr) != 15700L; // APPMODEL_ERROR_NO_PACKAGE
#else
    return false;
#endif
}

// Путь, по которому можно запустить эту же программу (в т.ч. с правами
// администратора). Exe внутри пакета MSIX так не запустить — только через
// псевдоним из манифеста (packaging/msix: corecode.exe).
inline QString launchCommandPath()
{
#ifdef Q_OS_WIN
    if (isPackagedApp())
        return QDir::toNativeSeparators(QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"))
                                        + QStringLiteral("/Microsoft/WindowsApps/corecode.exe"));
#endif
    return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
}
