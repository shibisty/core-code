#include "findbar.h"

#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QToolButton>
#include <QVBoxLayout>

#include <Qsci/qsciscintilla.h>

namespace {
constexpr int kMaxCountChars = 8 * 1024 * 1024; // больше — совпадения не считаем (долго)

QToolButton *toggle(const QString &text, QWidget *parent)
{
    auto *b = new QToolButton(parent);
    b->setText(text);
    b->setCheckable(true);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}
QToolButton *button(const QString &text, QWidget *parent)
{
    auto *b = new QToolButton(parent);
    b->setText(text);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}
} // namespace

FindBar::FindBar(QsciScintilla *editor, QWidget *parent) : QFrame(parent), m_editor(editor)
{
    setObjectName(QStringLiteral("findBar"));
    setFrameShape(QFrame::NoFrame);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 4, 6, 4);
    lay->setSpacing(3);

    auto *row1 = new QHBoxLayout;
    m_find = new QLineEdit(this);
    m_find->setClearButtonEnabled(true);
    m_find->installEventFilter(this);
    m_case = toggle(QStringLiteral("Aa"), this);
    m_word = toggle(QStringLiteral("W"), this);
    m_regex = toggle(QStringLiteral(".*"), this);
    m_prev = button(QStringLiteral("\u2191"), this);
    m_next = button(QStringLiteral("\u2193"), this);
    m_status = new QLabel(this);
    m_status->setMinimumWidth(110);
    m_close = button(QStringLiteral("\u2715"), this);
    row1->addWidget(m_find, 1);
    for (QWidget *w : {static_cast<QWidget *>(m_case), static_cast<QWidget *>(m_word), static_cast<QWidget *>(m_regex),
                       static_cast<QWidget *>(m_prev), static_cast<QWidget *>(m_next), static_cast<QWidget *>(m_status),
                       static_cast<QWidget *>(m_close)})
        row1->addWidget(w);
    lay->addLayout(row1);

    m_replaceRow = new QWidget(this);
    auto *row2 = new QHBoxLayout(m_replaceRow);
    row2->setContentsMargins(0, 0, 0, 0);
    m_replace = new QLineEdit(m_replaceRow);
    m_replace->setClearButtonEnabled(true);
    m_replace->installEventFilter(this);
    m_replaceBtn = button(QString(), m_replaceRow);
    m_replaceAllBtn = button(QString(), m_replaceRow);
    row2->addWidget(m_replace, 1);
    row2->addWidget(m_replaceBtn);
    row2->addWidget(m_replaceAllBtn);
    row2->addSpacing(130);
    lay->addWidget(m_replaceRow);

    connect(m_find, &QLineEdit::textChanged, this, [this] {
        // поиск по мере ввода — от начала текущего выделения
        if (!m_find->text().isEmpty() && regexValid())
            find(false, true);
        updateCount();
    });
    connect(m_next, &QToolButton::clicked, this, [this] { find(false, false); });
    connect(m_prev, &QToolButton::clicked, this, [this] { find(true, false); });
    for (QToolButton *b : {m_case, m_word, m_regex})
        connect(b, &QToolButton::toggled, this, [this] {
            updateCount();
            if (!m_find->text().isEmpty() && regexValid())
                find(false, true);
        });
    connect(m_replaceBtn, &QToolButton::clicked, this, &FindBar::replaceOne);
    connect(m_replaceAllBtn, &QToolButton::clicked, this, &FindBar::replaceAll);
    connect(m_close, &QToolButton::clicked, this, [this] {
        hide();
        m_editor->setFocus();
    });
    retranslate();
    hide();
}

void FindBar::retranslate()
{
    m_find->setPlaceholderText(tr("Find"));
    m_replace->setPlaceholderText(tr("Replace with"));
    m_case->setToolTip(tr("Match case"));
    m_word->setToolTip(tr("Whole words"));
    m_regex->setToolTip(tr("Regular expression (\\1 in the replacement inserts a group)"));
    m_prev->setToolTip(tr("Previous match (Shift+F3, Shift+Enter)"));
    m_next->setToolTip(tr("Next match (F3, Enter)"));
    m_replaceBtn->setText(tr("Replace"));
    m_replaceAllBtn->setText(tr("Replace All"));
    m_close->setToolTip(tr("Close (Esc)"));
}

void FindBar::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslate();
    QFrame::changeEvent(e);
}

void FindBar::open(bool replace)
{
    m_replaceRow->setVisible(replace);
    const QString sel = m_editor->selectedText();
    if (!sel.isEmpty() && !sel.contains(QLatin1Char('\n')) && sel.size() < 200) {
        QSignalBlocker b(m_find);
        m_find->setText(m_regex->isChecked() ? QRegularExpression::escape(sel) : sel);
    }
    show();
    m_find->setFocus();
    m_find->selectAll();
    updateCount();
}

bool FindBar::eventFilter(QObject *o, QEvent *e)
{
    if ((o == m_find || o == m_replace) && e->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (ke->key() == Qt::Key_Escape) {
            hide();
            m_editor->setFocus();
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            if (o == m_replace)
                (ke->modifiers() & Qt::ControlModifier) ? replaceAll() : replaceOne();
            else
                find(ke->modifiers() & Qt::ShiftModifier, false);
            return true;
        }
        if (ke->key() == Qt::Key_F3) {
            find(ke->modifiers() & Qt::ShiftModifier, false);
            return true;
        }
    }
    return QFrame::eventFilter(o, e);
}

bool FindBar::regexValid() const
{
    if (!m_regex->isChecked())
        return true;
    return QRegularExpression(m_find->text()).isValid();
}

bool FindBar::findNext(bool backwards)
{
    if (m_find->text().isEmpty()) {
        open(false);
        return false;
    }
    return find(backwards, false);
}

bool FindBar::find(bool backwards, bool fromSelectionStart)
{
    const QString expr = m_find->text();
    if (expr.isEmpty() || !regexValid())
        return false;
    int line = -1, index = -1;
    if (backwards || fromSelectionStart) {
        // назад — от начала выделения, иначе нашли бы то же самое совпадение
        int l1, i1, l2, i2;
        m_editor->getSelection(&l1, &i1, &l2, &i2);
        if (l1 >= 0) {
            line = l1;
            index = i1;
        }
    }
    const bool found = m_editor->findFirst(expr, m_regex->isChecked(), m_case->isChecked(), m_word->isChecked(),
                                           true /*wrap*/, !backwards, line, index, true, false, true /*cxx11 regex*/);
    QPalette pal = m_find->palette();
    m_find->setStyleSheet(found ? QString() : QStringLiteral("QLineEdit { background-color: rgba(209,52,56,60); }"));
    Q_UNUSED(pal)
    if (!found)
        m_status->setText(tr("No matches"));
    else
        updateCount();
    return found;
}

void FindBar::updateCount()
{
    const QString expr = m_find->text();
    if (expr.isEmpty()) {
        m_status->clear();
        m_find->setStyleSheet(QString());
        return;
    }
    if (!regexValid()) {
        m_status->setText(tr("Bad expression"));
        return;
    }
    if (m_editor->length() > kMaxCountChars) {
        m_status->clear();
        return;
    }
    QString pattern = m_regex->isChecked() ? expr : QRegularExpression::escape(expr);
    if (m_word->isChecked())
        pattern = QStringLiteral("\\b(?:%1)\\b").arg(pattern);
    const QRegularExpression re(pattern, m_case->isChecked() ? QRegularExpression::NoPatternOption
                                                            : QRegularExpression::CaseInsensitiveOption);
    const QString text = m_editor->text();
    int total = 0, current = 0;
    int l1, i1, l2, i2;
    m_editor->getSelection(&l1, &i1, &l2, &i2);
    const int selStart = l1 >= 0 ? m_editor->positionFromLineIndex(l1, i1) : -1;
    // позиции Scintilla — в байтах UTF-8; сравниваем по номеру совпадения в символах
    const int selChars = selStart >= 0 ? QString::fromUtf8(text.toUtf8().left(selStart)).size() : -1;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        if (m.capturedLength() == 0)
            continue;
        ++total;
        if (m.capturedStart() == selChars)
            current = total;
        if (total > 99999)
            break;
    }
    m_status->setText(total == 0 ? tr("No matches") : current ? tr("%1 of %2").arg(current).arg(total) : tr("%n match(es)", nullptr, total));
    m_find->setStyleSheet(total == 0 ? QStringLiteral("QLineEdit { background-color: rgba(209,52,56,60); }") : QString());
}

void FindBar::replaceOne()
{
    if (m_editor->isReadOnly() || m_find->text().isEmpty())
        return;
    // Выделено совпадение — заменяем его, затем ищем следующее
    if (m_editor->hasSelectedText()) {
        int l1, i1, l2, i2;
        m_editor->getSelection(&l1, &i1, &l2, &i2);
        if (find(false, true)) {
            int n1, j1, n2, j2;
            m_editor->getSelection(&n1, &j1, &n2, &j2);
            if (n1 == l1 && j1 == i1 && n2 == l2 && j2 == i2)
                m_editor->replace(m_replace->text()); // QScintilla подставит \\1 для regex
        }
    }
    find(false, false);
    updateCount();
}

void FindBar::replaceAll()
{
    if (m_editor->isReadOnly() || m_find->text().isEmpty() || !regexValid())
        return;
    QString pattern = m_regex->isChecked() ? m_find->text() : QRegularExpression::escape(m_find->text());
    if (m_word->isChecked())
        pattern = QStringLiteral("\\b(?:%1)\\b").arg(pattern);
    const QRegularExpression re(pattern, m_case->isChecked() ? QRegularExpression::NoPatternOption
                                                            : QRegularExpression::CaseInsensitiveOption);
    QString text = m_editor->text();
    int count = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext())
        if (it.next().capturedLength() > 0)
            ++count;
    if (count == 0) {
        m_status->setText(tr("No matches"));
        return;
    }
    QString repl = m_replace->text();
    if (!m_regex->isChecked())
        repl.replace(QLatin1Char('\\'), QStringLiteral("\\\\")); // буквальная замена: \ — просто символ
    text.replace(re, repl);

    int line, index;
    m_editor->getCursorPosition(&line, &index);
    const int first = m_editor->firstVisibleLine();
    m_editor->beginUndoAction(); // одна отмена (Ctrl+Z) на всю замену
    m_editor->selectAll();
    m_editor->replaceSelectedText(text);
    m_editor->endUndoAction();
    m_editor->setCursorPosition(qMin(line, m_editor->lines() - 1), 0);
    m_editor->setFirstVisibleLine(first);
    m_status->setText(tr("Replaced: %1").arg(count));
}
