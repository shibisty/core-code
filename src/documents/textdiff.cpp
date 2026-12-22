#include "textdiff.h"

#include <QVector>
#include <algorithm>

namespace TextDiff {

namespace {
struct Op { char kind; int a; int b; }; // ' ' — общая, '-' — только в старом (a), '+' — только в новом (b)

QStringList splitLines(const QString &t)
{
    QString s = t;
    s.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    QStringList l = s.split(QLatin1Char('\n'));
    if (!l.isEmpty() && l.last().isEmpty())
        l.removeLast(); // перевод строки в конце файла — не отдельная строка
    return l;
}
}

QString unified(const QString &oldText, const QString &newText, const QString &oldName, const QString &newName,
                int ctx, qint64 maxCells)
{
    const QStringList A = splitLines(oldText), B = splitLines(newText);
    if (A == B)
        return QString();

    // Общее начало и конец не сравниваем — обычно остаётся маленькая середина
    int pre = 0;
    while (pre < A.size() && pre < B.size() && A[pre] == B[pre])
        ++pre;
    int suf = 0;
    while (suf < A.size() - pre && suf < B.size() - pre && A[A.size() - 1 - suf] == B[B.size() - 1 - suf])
        ++suf;
    const int n = int(A.size()) - pre - suf, m = int(B.size()) - pre - suf;

    QVector<Op> ops;
    for (int i = 0; i < pre; ++i)
        ops.push_back({' ', i, i});
    if (qint64(n + 1) * (m + 1) > maxCells) {
        return QStringLiteral("--- %1\n+++ %2\n@@ The files differ in too many places to show line by line "
                              "(%3 vs %4 lines changed). @@\n").arg(oldName, newName).arg(n).arg(m);
    }
    // LCS по середине: таблица длин снизу вверх, потом проход сверху
    QVector<quint32> L(size_t(n + 1) * size_t(m + 1), 0);
    auto at = [&](int i, int j) -> quint32 & { return L[size_t(i) * size_t(m + 1) + size_t(j)]; };
    for (int i = n - 1; i >= 0; --i)
        for (int j = m - 1; j >= 0; --j)
            at(i, j) = A[pre + i] == B[pre + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    int i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && A[pre + i] == B[pre + j]) {
            ops.push_back({' ', pre + i, pre + j});
            ++i; ++j;
        } else if (i < n && (j == m || at(i + 1, j) >= at(i, j + 1))) {
            ops.push_back({'-', pre + i, pre + j}); // удалённые — раньше добавленных, как в git
            ++i;
        } else {
            ops.push_back({'+', pre + i, pre + j});
            ++j;
        }
    }
    for (int k = 0; k < suf; ++k)
        ops.push_back({' ', int(A.size()) - suf + k, int(B.size()) - suf + k});

    // Блоки: изменения с ctx строками вокруг, близкие блоки сливаются
    QString out = QStringLiteral("--- %1\n+++ %2\n").arg(oldName, newName);
    const int total = int(ops.size());
    int k = 0;
    while (k < total) {
        while (k < total && ops[k].kind == ' ')
            ++k;
        if (k >= total)
            break;
        int start = std::max(0, k - ctx);
        int end = k;
        // Расширяем, пока между изменениями не больше 2*ctx общих строк
        int lastChange = k;
        for (int e = k; e < total; ++e) {
            if (ops[e].kind != ' ')
                lastChange = e;
            else if (e - lastChange > 2 * ctx)
                break;
            end = e;
        }
        end = std::min(total - 1, lastChange + ctx);
        int aStart = -1, bStart = -1, aLen = 0, bLen = 0;
        QString body;
        for (int e = start; e <= end; ++e) {
            const Op &op = ops[e];
            if (op.kind != '+') { if (aStart < 0) aStart = op.a; ++aLen; }
            if (op.kind != '-') { if (bStart < 0) bStart = op.b; ++bLen; }
            const QString &line = op.kind == '+' ? B[op.b] : A[op.a];
            body += QLatin1Char(op.kind) + line + QLatin1Char('\n');
        }
        if (aStart < 0) aStart = ops[start].a;
        if (bStart < 0) bStart = ops[start].b;
        out += QStringLiteral("@@ -%1,%2 +%3,%4 @@\n").arg(aLen ? aStart + 1 : aStart).arg(aLen)
                   .arg(bLen ? bStart + 1 : bStart).arg(bLen);
        out += body;
        k = end + 1;
    }
    return out;
}

Stats stats(const QString &d)
{
    Stats s;
    for (const QString &l : d.split(QLatin1Char('\n'))) {
        if (l.startsWith(QLatin1String("+++")) || l.startsWith(QLatin1String("---")))
            continue;
        if (l.startsWith(QLatin1Char('+')))
            ++s.added;
        else if (l.startsWith(QLatin1Char('-')))
            ++s.removed;
    }
    return s;
}

} // namespace TextDiff
