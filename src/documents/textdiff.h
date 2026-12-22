#pragma once

#include <QString>
#include <QStringList>

// Построчное сравнение двух текстов — унифицированный diff (как git diff):
// заголовки ---/+++, блоки @@ с contextLines строками контекста.
// Пусто — тексты совпадают. Для очень больших различий (после отсечения
// общего начала и конца больше maxCells сравнений) — короткая сводка вместо diff.
namespace TextDiff {

QString unified(const QString &oldText, const QString &newText,
                const QString &oldName, const QString &newName,
                int contextLines = 3, qint64 maxCells = 16'000'000);

struct Stats { int added = 0; int removed = 0; };
Stats stats(const QString &unifiedDiff);

} // namespace TextDiff
