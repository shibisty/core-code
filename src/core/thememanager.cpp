#include "thememanager.h"

#include <QSettings>
#include <QApplication>
#include <QFile>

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

Theme ThemeManager::load(bool dark)
{
    Theme fallback = dark ? builtinDark() : builtinLight();

    QString fileName = dark ? "dark.ini" : "light.ini";
    // Сначала — правимая копия рядом с программой, иначе — встроенная в ресурсы
    QString path = QApplication::applicationDirPath() + "/themes/" + fileName;
    if (!QFile::exists(path))
        path = ":/themes/" + fileName;
    if (!QFile::exists(path))
        return fallback;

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
