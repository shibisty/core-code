#pragma once

#include <QColor>
#include <QFont>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

// Подсветка унифицированного diff: + зелёным, - красным, @@ синим, заголовки жирным
class DiffHighlighter : public QSyntaxHighlighter
{
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
    void highlightBlock(const QString &text) override
    {
        QTextCharFormat f;
        if (text.startsWith(QLatin1String("+++")) || text.startsWith(QLatin1String("---"))
            || text.startsWith(QLatin1String("diff ")) || text.startsWith(QLatin1String("index "))) {
            f.setFontWeight(QFont::Bold);
        } else if (text.startsWith(QLatin1Char('+'))) {
            f.setBackground(QColor(46, 160, 67, 70));
        } else if (text.startsWith(QLatin1Char('-'))) {
            f.setBackground(QColor(248, 81, 73, 70));
        } else if (text.startsWith(QLatin1String("@@"))) {
            f.setForeground(QColor(88, 140, 230));
        } else {
            return;
        }
        setFormat(0, int(text.length()), f);
    }
};
