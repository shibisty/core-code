#include "findinfilesview.h"
#include "aitools.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

FindInFilesView::FindInFilesView(ToolHost *host, QWidget *parent) : ToolView(parent), m_host(host)
{
    m_query = new QLineEdit(this);
    m_query->setClearButtonEnabled(true);
    m_folder = new QLineEdit(this);
    m_case = new QCheckBox(this);
    m_regex = new QCheckBox(this);
    m_go = new QPushButton(this);
    m_status = new QLabel(this);
    m_results = new QTreeWidget(this);
    m_results->setHeaderHidden(true);
    m_results->setColumnCount(1);
    m_results->setUniformRowHeights(true);
    m_results->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    auto *row = new QHBoxLayout;
    row->addWidget(m_query, 3);
    row->addWidget(m_folder, 2);
    row->addWidget(m_case);
    row->addWidget(m_regex);
    row->addWidget(m_go);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->addLayout(row);
    lay->addWidget(m_status);
    lay->addWidget(m_results, 1);
    setFocusProxy(m_query);

    connect(m_query, &QLineEdit::returnPressed, this, &FindInFilesView::search);
    connect(m_folder, &QLineEdit::returnPressed, this, &FindInFilesView::search);
    connect(m_go, &QPushButton::clicked, this, &FindInFilesView::search);
    connect(m_results, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *it) {
        const QString path = it->data(0, Qt::UserRole).toString();
        if (!path.isEmpty())
            m_host->openFileAt(path, it->data(0, Qt::UserRole + 1).toInt());
    });
    retranslate();
}

QString FindInFilesView::toolTitle() const
{
    return QCoreApplication::translate("Tools", "Find in Files");
}

void FindInFilesView::retranslate()
{
    m_query->setPlaceholderText(tr("Text to find in all files"));
    m_folder->setPlaceholderText(tr("Folder (empty: the whole connection)"));
    m_case->setText(tr("Match case"));
    m_regex->setText(tr("Regex"));
    m_go->setText(tr("Find"));
}

void FindInFilesView::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslate();
    ToolView::changeEvent(e);
}

void FindInFilesView::showEvent(QShowEvent *e)
{
    ToolView::showEvent(e);
    if (m_folder->text().isEmpty())
        m_folder->setText(m_host->currentRoot());
    QTimer::singleShot(0, m_query, [q = m_query] { q->setFocus(); q->selectAll(); });
}

void FindInFilesView::setQuery(const QString &text)
{
    if (!text.isEmpty() && !text.contains(QLatin1Char('\n')))
        m_query->setText(text);
    if (m_folder->text().isEmpty())
        m_folder->setText(m_host->currentRoot());
    m_query->setFocus();
    m_query->selectAll();
}

void FindInFilesView::search()
{
    const QString query = m_query->text();
    if (query.isEmpty())
        return;
    if (m_regex->isChecked() && !QRegularExpression(query).isValid()) {
        m_status->setText(tr("Bad regular expression"));
        return;
    }
    QString folder = m_folder->text().trimmed();
    if (folder.isEmpty())
        folder = m_host->currentRoot();
    m_results->clear();
    m_status->setText(tr("Searching\u2026"));
    m_go->setEnabled(false);
    const int gen = ++m_gen;

    // Тот же поиск, что у ИИ: локально — свой обход, по SSH — grep на сервере
    const QJsonObject args{{QStringLiteral("query"), query},
                           {QStringLiteral("path"), folder},
                           {QStringLiteral("regex"), m_regex->isChecked()},
                           {QStringLiteral("ignore_case"), !m_case->isChecked()},
                           {QStringLiteral("max_results"), 1000}};
    AiTools::call(QStringLiteral("search_text"), args, AiTools::Policy::ReadOnly,
                  [](const QString &, const QString &, std::function<void(bool)> done) { done(false); },
                  [this, gen, folder](const AiTools::Result &r) {
        if (gen != m_gen)
            return;
        m_go->setEnabled(true);
        if (r.error) {
            m_status->setText(r.text);
            return;
        }
        // Строки «путь:строка: текст» (путь — относительно папки поиска; у grep — «./путь»)
        static const QRegularExpression lineRe(QStringLiteral("^(.+?):(\\d+):\\s?(.*)$"));
        QHash<QString, QTreeWidgetItem *> files;
        int hits = 0;
        bool truncated = false;
        for (const QString &line : r.text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (line.startsWith(QLatin1String("[..."))) {
                truncated = true;
                continue;
            }
            const auto m = lineRe.match(line);
            if (!m.hasMatch())
                continue;
            QString rel = m.captured(1);
            if (rel.startsWith(QLatin1String("./")))
                rel = rel.mid(2);
            const QString full = QDir::cleanPath(folder + QLatin1Char('/') + rel);
            QTreeWidgetItem *&file = files[full];
            if (!file) {
                file = new QTreeWidgetItem(m_results, {rel});
                file->setData(0, Qt::UserRole, full);
                file->setFirstColumnSpanned(true);
                QFont f = file->font(0);
                f.setBold(true);
                file->setFont(0, f);
            }
            const int lineNo = m.captured(2).toInt();
            auto *it = new QTreeWidgetItem(file, {QStringLiteral("%1: %2").arg(lineNo, 5).arg(m.captured(3).trimmed())});
            it->setData(0, Qt::UserRole, full);
            it->setData(0, Qt::UserRole + 1, lineNo);
            ++hits;
        }
        for (QTreeWidgetItem *f : std::as_const(files))
            f->setText(0, QStringLiteral("%1  (%2)").arg(f->text(0)).arg(f->childCount()));
        m_results->expandAll();
        if (hits == 0)
            m_status->setText(tr("No matches."));
        else
            m_status->setText(tr("%1 matches in %2 files%3").arg(hits).arg(files.size())
                                  .arg(truncated ? tr(" (first %1 shown; narrow the search)").arg(hits) : QString()));
    });
}

void FindInFilesView::setFolder(const QString &dir)
{
    m_folder->setText(dir);
    m_query->setFocus();
}
