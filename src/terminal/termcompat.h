#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QString>

// Мелочи, которые терминал взял из Проводника 2 (i18n/uiutil).
inline QString L(const char *text) { return QString::fromUtf8(text); }
inline QString launchCommandPath() { return QDir::toNativeSeparators(QCoreApplication::applicationFilePath()); }
