#include "diffdialog.h"

#include "diffhighlighter.h"
#include "textdiff.h"

#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

DiffDialog::DiffDialog(const QString &title, const QString &diff, bool offerChoices, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(title);
    resize(900, 640);
    auto *lay = new QVBoxLayout(this);

    const TextDiff::Stats st = TextDiff::stats(diff);
    auto *summary = new QLabel(this);
    summary->setText(diff.isEmpty()
        ? tr("The server version and yours are the same.")
        : tr("Lines marked <b>-</b> are only on the server, lines marked <b>+</b> only in your version "
             "(%1 removed, %2 added).").arg(st.removed).arg(st.added));
    summary->setWordWrap(true);
    lay->addWidget(summary);

    auto *view = new QPlainTextEdit(this);

    view->setLayoutDirection(Qt::LeftToRight); // a diff reads left-to-right in any language
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    new DiffHighlighter(view->document());
    view->setPlainText(diff);
    lay->addWidget(view, 1);

    auto *box = new QDialogButtonBox(this);
    if (offerChoices) {
        QPushButton *server = box->addButton(tr("Use Server Version"), QDialogButtonBox::DestructiveRole);
        server->setToolTip(tr("Reload the file from the server; your unsaved changes are lost."));
        connect(server, &QPushButton::clicked, this, [this] { m_choice = UseServer; accept(); });
        QPushButton *mine = box->addButton(tr("Keep Mine"), QDialogButtonBox::AcceptRole);
        mine->setToolTip(tr("Keep your version; saving will replace the server version."));
        connect(mine, &QPushButton::clicked, this, [this] { m_choice = KeepMine; accept(); });
    }
    QPushButton *close = box->addButton(QDialogButtonBox::Close);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    lay->addWidget(box);
}
