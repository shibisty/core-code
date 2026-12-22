#pragma once

#include "theme.h"

#include <QStringList>

// Загружает цвета темы из внешнего .ini-файла (themes/<id>.ini рядом с
// исполняемым файлом), чтобы менять оформление можно было без пересборки —
// просто правкой текстового файла. Если файл не найден или в нём не хватает
// каких-то ключей — используются встроенные значения по умолчанию (для
// отсутствующих ключей по отдельности), так что частично заполненный файл
// тоже работает, а без файла вообще приложение не падает.
//
// Встроенные темы: light, dark, hc-dark и hc-light (высокий контраст).
// Любой другой themes/<id>.ini рядом с программой появится в списке тем
// под именем из ключа Name.
// Особый id "system" — светлая или тёмная по настройке системы.
class ThemeManager
{
public:
    static Theme load(const QString &id);
    static Theme load(bool dark) { return load(dark ? QStringLiteral("dark") : QStringLiteral("light")); }

    static QStringList ids();                       // "system", встроенные, затем свои из themes/
    static QString displayName(const QString &id);  // переведённое имя для списка
    static bool systemPrefersDark();                // Qt 6.5+: схема ОС; иначе — по палитре
    static QString resolve(const QString &id);      // "system" -> "light"/"dark"

private:
    static Theme builtin(const QString &id);
    static Theme builtinDark();
    static Theme builtinLight();
    static Theme builtinHighContrastDark();
    static Theme builtinHighContrastLight();
};
