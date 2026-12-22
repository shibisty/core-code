#include "thememanager.h"

#include <QSettings>
#include <QApplication>
#include <QFile>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>

static QColor readColor(QSettings &s, const QString &key, const QColor &fallback)
{
    QString v = s.value(key).toString();
    if (v.isEmpty())
        return fallback;
    QColor c(v);
    return c.isValid() ? c : fallback;
}

Theme ThemeManager::builtinDark()
{
    Theme t;
    t.isDark = true;
    t.windowBackground = QColor("#1e1e20");
    t.windowForeground = QColor("#e8e8ea");
    t.panelBackground = QColor("#232326");
    t.border = QColor("#3a3a3d");
    t.treeBackground = QColor("#1e1e20");
    t.treeForeground = QColor("#e8e8ea");
    t.treeSelectionBackground = QColor("#3a3a3d");
    t.editorBackground = QColor("#1e1e20");
    t.editorForeground = QColor("#e8e8ea");
    t.editorSelectionBackground = QColor("#3a5f8a");
    t.editorSelectionForeground = QColor("#ffffff");
    t.caretLineBackground = QColor("#2a2a2d");
    t.caretForeground = QColor("#ffffff");
    t.marginBackground = QColor("#232326");
    t.marginForeground = QColor("#7a7a7d");
    t.syntaxKeyword = QColor("#4fc1ff");
    t.syntaxComment = QColor("#6a9955");
    t.syntaxString = QColor("#ce9178");
    t.syntaxNumber = QColor("#b5cea8");
    t.syntaxOperator = QColor("#d4d4d4");
    t.syntaxPreprocessor = QColor("#c586c0");
    t.syntaxClassName = QColor("#4ec9b0");
    return t;
}

Theme ThemeManager::builtinLight()
{
    Theme t;
    t.isDark = false;
    t.windowBackground = QColor("#ffffff");
    t.windowForeground = QColor("#1c1c1e");
    t.panelBackground = QColor("#f5f5f7");
    t.border = QColor("#e0e0e2");
    t.treeBackground = QColor("#ffffff");
    t.treeForeground = QColor("#1c1c1e");
    t.treeSelectionBackground = QColor("#d6e4ff");
    t.editorBackground = QColor("#ffffff");
    t.editorForeground = QColor("#1c1c1e");
    t.editorSelectionBackground = QColor("#add6ff");
    t.editorSelectionForeground = QColor("#000000");
    t.caretLineBackground = QColor("#f5f9ff");
    t.caretForeground = QColor("#000000");
    t.marginBackground = QColor("#f5f5f7");
    t.marginForeground = QColor("#8a8a8d");
    t.syntaxKeyword = QColor("#0000ff");
    t.syntaxComment = QColor("#008000");
    t.syntaxString = QColor("#a31515");
    t.syntaxNumber = QColor("#098658");
    t.syntaxOperator = QColor("#1c1c1e");
    t.syntaxPreprocessor = QColor("#af00db");
    t.syntaxClassName = QColor("#267f99");
    return t;
}

Theme ThemeManager::builtinHighContrastDark()
{
    // Чёрный фон, белый текст, жёлтое выделение — контраст выше 7:1 (WCAG AAA)
    Theme t;
    t.isDark = true;
    t.windowBackground = QColor("#000000");
    t.windowForeground = QColor("#ffffff");
    t.panelBackground = QColor("#000000");
    t.border = QColor("#ffffff");
    t.treeBackground = QColor("#000000");
    t.treeForeground = QColor("#ffffff");
    t.treeSelectionBackground = QColor("#1a4d8f");
    t.editorBackground = QColor("#000000");
    t.editorForeground = QColor("#ffffff");
    t.editorSelectionBackground = QColor("#ffff00");
    t.editorSelectionForeground = QColor("#000000");
    t.caretLineBackground = QColor("#1c1c1c");
    t.caretForeground = QColor("#ffff00");
    t.marginBackground = QColor("#000000");
    t.marginForeground = QColor("#ffffff");
    t.syntaxKeyword = QColor("#7fd0ff");
    t.syntaxComment = QColor("#8fe388");
    t.syntaxString = QColor("#ffb86c");
    t.syntaxNumber = QColor("#d7ffaf");
    t.syntaxOperator = QColor("#ffffff");
    t.syntaxPreprocessor = QColor("#ff9cf5");
    t.syntaxClassName = QColor("#5ff5d7");
    return t;
}

Theme ThemeManager::builtinHighContrastLight()
{
    Theme t;
    t.isDark = false;
    t.windowBackground = QColor("#ffffff");
    t.windowForeground = QColor("#000000");
    t.panelBackground = QColor("#ffffff");
    t.border = QColor("#000000");
    t.treeBackground = QColor("#ffffff");
    t.treeForeground = QColor("#000000");
    t.treeSelectionBackground = QColor("#b7d4ff");
    t.editorBackground = QColor("#ffffff");
    t.editorForeground = QColor("#000000");
    t.editorSelectionBackground = QColor("#0037a6");
    t.editorSelectionForeground = QColor("#ffffff");
    t.caretLineBackground = QColor("#eef3ff");
    t.caretForeground = QColor("#000000");
    t.marginBackground = QColor("#ffffff");
    t.marginForeground = QColor("#000000");
    t.syntaxKeyword = QColor("#0000c8");
    t.syntaxComment = QColor("#005a00");
    t.syntaxString = QColor("#8b0000");
    t.syntaxNumber = QColor("#004d40");
    t.syntaxOperator = QColor("#000000");
    t.syntaxPreprocessor = QColor("#6a0080");
    t.syntaxClassName = QColor("#00536b");
    return t;
}

Theme ThemeManager::builtin(const QString &id)
{
    if (id == QLatin1String("dark"))
        return builtinDark();
    if (id == QLatin1String("hc-dark"))
        return builtinHighContrastDark();
    if (id == QLatin1String("hc-light"))
        return builtinHighContrastLight();
    return builtinLight();
}

static const QStringList kBuiltinIds = {QStringLiteral("light"), QStringLiteral("dark"),
                                        QStringLiteral("hc-dark"), QStringLiteral("hc-light")};

static QString themeFilePath(const QString &id)
{
    const QString fileName = id + QStringLiteral(".ini");
    QString path = QApplication::applicationDirPath() + QStringLiteral("/themes/") + fileName;
    if (!QFile::exists(path))
        path = QStringLiteral(":/themes/") + fileName;
    return QFile::exists(path) ? path : QString();
}

bool ThemeManager::systemPrefersDark()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const Qt::ColorScheme cs = QGuiApplication::styleHints()->colorScheme();
    if (cs != Qt::ColorScheme::Unknown)
        return cs == Qt::ColorScheme::Dark;
#endif
    // Палитра системы — запомненная при первом вызове: потом её заменяет палитра темы
    static const bool dark = [] {
        const QPalette pal = QGuiApplication::palette();
        return pal.color(QPalette::Window).lightness() < pal.color(QPalette::WindowText).lightness();
    }();
    return dark;
}

QString ThemeManager::resolve(const QString &id)
{
    if (id == QLatin1String("system") || id.isEmpty())
        return systemPrefersDark() ? QStringLiteral("dark") : QStringLiteral("light");
    if (!kBuiltinIds.contains(id) && themeFilePath(id).isEmpty())
        return QStringLiteral("light");
    return id;
}

QStringList ThemeManager::ids()
{
    QStringList out{QStringLiteral("system")};
    out << kBuiltinIds;
    const QDir dir(QApplication::applicationDirPath() + QStringLiteral("/themes"));
    for (const QFileInfo &fi : dir.entryInfoList({QStringLiteral("*.ini")}, QDir::Files, QDir::Name))
        if (!out.contains(fi.completeBaseName()))
            out << fi.completeBaseName();
    return out;
}

QString ThemeManager::displayName(const QString &id)
{
    if (id == QLatin1String("system"))
        return QCoreApplication::translate("Themes", "System");
    if (id == QLatin1String("light"))
        return QCoreApplication::translate("Themes", "Light");
    if (id == QLatin1String("dark"))
        return QCoreApplication::translate("Themes", "Dark");
    if (id == QLatin1String("hc-dark"))
        return QCoreApplication::translate("Themes", "High Contrast Dark");
    if (id == QLatin1String("hc-light"))
        return QCoreApplication::translate("Themes", "High Contrast Light");
    const QString path = themeFilePath(id);
    if (!path.isEmpty()) {
        QSettings s(path, QSettings::IniFormat);
        const QString name = s.value(QStringLiteral("Theme/Name")).toString();
        if (!name.isEmpty())
            return name;
    }
    return id;
}

Theme ThemeManager::load(const QString &requested)
{
    const QString id = resolve(requested);
    Theme fallback = builtin(id);
    const QString path = themeFilePath(id);
    if (path.isEmpty())
        return fallback;
    if (!kBuiltinIds.contains(id)) // своя тема: недостающие ключи — из светлой или тёмной
        fallback = QSettings(path, QSettings::IniFormat).value(QStringLiteral("Theme/IsDark")).toBool() ? builtinDark()
                                                                                                    : builtinLight();
    const bool dark = fallback.isDark;

    QSettings s(path, QSettings::IniFormat);
    s.beginGroup("Theme");

    Theme t;
    t.isDark = s.value("IsDark", dark).toBool();
    t.windowBackground = readColor(s, "WindowBackground", fallback.windowBackground);
    t.windowForeground = readColor(s, "WindowForeground", fallback.windowForeground);
    t.panelBackground = readColor(s, "PanelBackground", fallback.panelBackground);
    t.border = readColor(s, "Border", fallback.border);
    t.treeBackground = readColor(s, "TreeBackground", fallback.treeBackground);
    t.treeForeground = readColor(s, "TreeForeground", fallback.treeForeground);
    t.treeSelectionBackground = readColor(s, "TreeSelectionBackground", fallback.treeSelectionBackground);
    t.editorBackground = readColor(s, "EditorBackground", fallback.editorBackground);
    t.editorForeground = readColor(s, "EditorForeground", fallback.editorForeground);
    t.editorSelectionBackground = readColor(s, "EditorSelectionBackground", fallback.editorSelectionBackground);
    t.editorSelectionForeground = readColor(s, "EditorSelectionForeground", fallback.editorSelectionForeground);
    t.caretLineBackground = readColor(s, "CaretLineBackground", fallback.caretLineBackground);
    t.caretForeground = readColor(s, "CaretForeground", fallback.caretForeground);
    t.marginBackground = readColor(s, "MarginBackground", fallback.marginBackground);
    t.marginForeground = readColor(s, "MarginForeground", fallback.marginForeground);
    t.syntaxKeyword = readColor(s, "SyntaxKeyword", fallback.syntaxKeyword);
    t.syntaxComment = readColor(s, "SyntaxComment", fallback.syntaxComment);
    t.syntaxString = readColor(s, "SyntaxString", fallback.syntaxString);
    t.syntaxNumber = readColor(s, "SyntaxNumber", fallback.syntaxNumber);
    t.syntaxOperator = readColor(s, "SyntaxOperator", fallback.syntaxOperator);
    t.syntaxPreprocessor = readColor(s, "SyntaxPreprocessor", fallback.syntaxPreprocessor);
    t.syntaxClassName = readColor(s, "SyntaxClassName", fallback.syntaxClassName);

    s.endGroup();
    return t;
}
