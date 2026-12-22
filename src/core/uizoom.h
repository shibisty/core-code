#pragma once

#include <QFont>
#include <QString>

// Масштаб областей окна и размер шрифта интерфейса (настройки доступности).
//
// Область — часть окна с собственным масштабом: дерево файлов (левая панель),
// чат (правая), нижняя панель (терминалы, поиск) и центр с вкладками.
// Масштаб центра — это масштаб редактора кода (TextEditorView::zoom(), в
// пунктах шрифта); у остальных — проценты (50–300 %).
namespace UiZoom {

enum Area { Tree, Chat, Bottom, Center };

int percent(Area area);                 // 100 — как есть
void setPercent(Area area, int percent);
double factor(Area area);               // 1.0 — как есть; для Center — из масштаба редактора
QString areaName(Area area);            // переведённое имя для строки состояния

// Шрифт интерфейса: 0 — системный размер, иначе — размер в пунктах
int interfaceFontSize();
void setInterfaceFontSize(int pt);
QFont interfaceFont();                  // системный шрифт с нужным размером
void rememberSystemFont(const QFont &f); // вызвать один раз до первой смены шрифта приложения

QFont scaled(const QFont &base, double factor);

// Поставить шрифт интерфейса приложению: базовый и шрифты классов, которые
// задаёт платформа отдельно (меню, строка состояния, подсказки на Windows) —
// иначе они не растут вместе с остальным текстом.
void applyInterfaceFont();

// Шрифт области — виджету и всем вложенным, кроме тех, где шрифт задан
// своим кодом (терминал, diff, редактор). Нужен явно: внутри окна с таблицей
// стилей часть виджетов (QTextBrowser и др.) шрифт родителя не наследует.
void applyFontTree(QWidget *root, const QFont &font);

// Курсор редактора: ширина 1–4 px и мигание
int caretWidth();
bool caretBlink();

} // namespace UiZoom
