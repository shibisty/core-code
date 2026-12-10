#pragma once

#include <QColor>

// Все цвета темы оформления — как для "родного" Qt-интерфейса (меню, дерево
// файлов, статус-бар — красятся через QSS), так и для самого редактора
// (Scintilla не умеет стилизоваться через QSS вообще, у неё своё API для
// цвета — поэтому эти поля применяются отдельно, через QsciScintilla/QsciLexer).
struct Theme
{
    bool isDark = false;

    QColor windowBackground;
    QColor windowForeground;
    QColor panelBackground;   // меню, тулбар, статус-бар
    QColor border;

    QColor treeBackground;
    QColor treeForeground;
    QColor treeSelectionBackground;

    QColor editorBackground;
    QColor editorForeground;
    QColor editorSelectionBackground;
    QColor editorSelectionForeground;
    QColor caretLineBackground;
    QColor caretForeground;
    QColor marginBackground;
    QColor marginForeground;

    QColor syntaxKeyword;
    QColor syntaxComment;
    QColor syntaxString;
    QColor syntaxNumber;
    QColor syntaxOperator;
    QColor syntaxPreprocessor;
    QColor syntaxClassName;
};
