#include "accessibilitydialog.h"

#include "languages.h"
#include "texteditorview.h"
#include "thememanager.h"
#include "uizoom.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace {
const QStringList kKeys = {
    QStringLiteral("ui/theme"),     QStringLiteral("ui/fontSize"),     QStringLiteral("editor/font"),
    QStringLiteral("editor/zoom"),  QStringLiteral("zoom/tree"),       QStringLiteral("zoom/chat"),
    QStringLiteral("zoom/bottom"),  QStringLiteral("editor/caretWidth"), QStringLiteral("editor/caretBlink"),
};
const int kUiSizes[] = {9, 10, 11, 12, 13, 14, 16, 18, 20, 24};
}

bool AccessibilityDialog::firstRunDone()
{
    return QSettings().value(QStringLiteral("ui/setupDone"), false).toBool();
}

void AccessibilityDialog::markFirstRunDone()
{
    QSettings().setValue(QStringLiteral("ui/setupDone"), true);
}

AccessibilityDialog::AccessibilityDialog(const Hooks &hooks, bool firstRun, QWidget *parent)
    : QDialog(parent), m_hooks(hooks), m_firstRun(firstRun)
{
    QSettings s;
    for (const QString &k : kKeys)
        m_snapshot.insert(k, s.contains(k) ? s.value(k) : QVariant());
    m_snapshotLanguage = s.value(QStringLiteral("ui/language"), QStringLiteral("en")).toString();

    auto *lay = new QVBoxLayout(this);
    m_intro = new QLabel(this);
    m_intro->setWordWrap(true);
    lay->addWidget(m_intro);

    m_form = new QFormLayout;
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_language = new QComboBox(this);
    for (const auto &l : interfaceLanguages())
        m_language->addItem(isReviewedLanguage(l.second) ? l.first : l.first + QStringLiteral(" (beta)"),
                            l.second);
    m_theme = new QComboBox(this);
    m_uiFont = new QComboBox(this);
    m_editorFamily = new QFontComboBox(this);
    m_editorFamily->setFontFilters(QFontComboBox::MonospacedFonts);
    m_editorSize = new QSpinBox(this);
    m_editorSize->setRange(6, 48);
    m_editorSize->setSuffix(QStringLiteral(" pt"));
    auto *editorRow = new QHBoxLayout;
    editorRow->addWidget(m_editorFamily, 1);
    editorRow->addWidget(m_editorSize);
    auto percentBox = [this] {
        auto *b = new QSpinBox(this);
        b->setRange(50, 300);
        b->setSingleStep(10);
        b->setSuffix(QStringLiteral(" %"));
        return b;
    };
    m_tree = percentBox();
    m_chat = percentBox();
    m_bottom = percentBox();
    m_caretWidth = new QSpinBox(this);
    m_caretWidth->setRange(1, 4);
    m_caretWidth->setSuffix(QStringLiteral(" px"));
    m_caretBlink = new QCheckBox(this);

    m_form->addRow(new QLabel(this), m_language);
    m_form->addRow(new QLabel(this), m_theme);
    m_form->addRow(new QLabel(this), m_uiFont);
    m_form->addRow(new QLabel(this), editorRow);
    m_form->addRow(new QLabel(this), m_tree);
    m_form->addRow(new QLabel(this), m_chat);
    m_form->addRow(new QLabel(this), m_bottom);
    m_form->addRow(new QLabel(this), m_caretWidth);
    m_form->addRow(QString(), m_caretBlink);
    lay->addLayout(m_form);

    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    m_note->setEnabled(false);
    lay->addWidget(m_note);

    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, this);
    lay->addWidget(m_buttons);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this,
            &AccessibilityDialog::restoreDefaults);

    retranslate();
    load();

    connect(m_language, &QComboBox::currentIndexChanged, this, [this] {
        if (m_loading || !m_hooks.setLanguage)
            return;
        m_hooks.setLanguage(m_language->currentData().toString()); // придёт LanguageChange -> retranslate()
    });
    for (QComboBox *c : {m_theme, m_uiFont})
        connect(c, &QComboBox::currentIndexChanged, this, &AccessibilityDialog::changed);
    connect(m_editorFamily, &QFontComboBox::currentFontChanged, this, &AccessibilityDialog::changed);
    for (QSpinBox *b : {m_editorSize, m_tree, m_chat, m_bottom, m_caretWidth})
        connect(b, &QSpinBox::valueChanged, this, &AccessibilityDialog::changed);
    connect(m_caretBlink, &QCheckBox::toggled, this, &AccessibilityDialog::changed);

    setMinimumWidth(520);
}

void AccessibilityDialog::fillThemes()
{
    const QString current = m_theme->currentData().toString().isEmpty()
                                ? QSettings().value(QStringLiteral("ui/theme"), QStringLiteral("light")).toString()
                                : m_theme->currentData().toString();
    const bool was = m_loading;
    m_loading = true;
    m_theme->clear();
    for (const QString &id : ThemeManager::ids())
        m_theme->addItem(ThemeManager::displayName(id), id);
    m_theme->setCurrentIndex(qMax(0, m_theme->findData(current)));

    const int ui = m_uiFont->currentData().isValid() ? m_uiFont->currentData().toInt() : UiZoom::interfaceFontSize();
    m_uiFont->clear();
    m_uiFont->addItem(tr("System default"), 0);
    for (int pt : kUiSizes)
        m_uiFont->addItem(tr("%1 pt").arg(pt), pt);
    int idx = m_uiFont->findData(ui);
    if (idx < 0) {
        m_uiFont->addItem(tr("%1 pt").arg(ui), ui);
        idx = m_uiFont->count() - 1;
    }
    m_uiFont->setCurrentIndex(idx);
    m_loading = was;
}

void AccessibilityDialog::retranslate()
{
    setWindowTitle(m_firstRun ? tr("Welcome to Core Code") : tr("Accessibility & Appearance"));
    m_intro->setText(m_firstRun
        ? tr("<b>Set up Core Code so it is comfortable for you.</b><br>Changes are shown right away. "
             "You can change them later in <i>View → Accessibility &amp; Appearance…</i> or with the "
             "<b>Aa</b> button in the top bar.")
        : tr("Changes are shown right away. <i>Cancel</i> brings back the previous settings."));
    auto label = [this](int row, const QString &text) {
        if (QLayoutItem *it = m_form->itemAt(row, QFormLayout::LabelRole))
            if (auto *l = qobject_cast<QLabel *>(it->widget()))
                l->setText(text);
    };
    label(0, tr("Language:"));
    label(1, tr("Theme:"));
    label(2, tr("Interface text size:"));
    label(3, tr("Editor font:"));
    label(4, tr("File tree size:"));
    label(5, tr("Right panel size:"));
    label(6, tr("Bottom panel size:"));
    label(7, tr("Cursor width:"));
    m_caretBlink->setText(tr("Blinking cursor"));
    m_editorSize->setSuffix(tr(" pt"));
    m_caretWidth->setSuffix(tr(" px"));
    m_theme->setToolTip(tr("High contrast themes use black or white backgrounds and bright text."));
    m_note->setText(tr("Tip: Ctrl + mouse wheel, Ctrl+= and Ctrl+- zoom the part of the window under the "
                       "cursor or with the focus: code, file tree, right panel (Claude, Git) or bottom panel. Ctrl+0 resets it."));
    m_buttons->button(QDialogButtonBox::RestoreDefaults)->setText(tr("Restore Defaults"));
    fillThemes();
}

void AccessibilityDialog::load()
{
    m_loading = true;
    QSettings s;
    m_language->setCurrentIndex(qMax(0, m_language->findData(s.value(QStringLiteral("ui/language"), QStringLiteral("en")).toString())));
    m_theme->setCurrentIndex(qMax(0, m_theme->findData(s.value(QStringLiteral("ui/theme"), QStringLiteral("light")).toString())));
    int idx = m_uiFont->findData(UiZoom::interfaceFontSize());
    m_uiFont->setCurrentIndex(qMax(0, idx));
    const QFont ef = TextEditorView::editorFont();
    m_editorFamily->setCurrentFont(ef);
    m_editorSize->setValue(qRound(ef.pointSizeF() + TextEditorView::zoom()));
    m_tree->setValue(UiZoom::percent(UiZoom::Tree));
    m_chat->setValue(UiZoom::percent(UiZoom::Chat));
    m_bottom->setValue(UiZoom::percent(UiZoom::Bottom));
    m_caretWidth->setValue(UiZoom::caretWidth());
    m_caretBlink->setChecked(UiZoom::caretBlink());
    m_loading = false;
}

void AccessibilityDialog::changed()
{
    if (m_loading)
        return;
    QSettings s;
    s.setValue(QStringLiteral("ui/theme"), m_theme->currentData().toString());
    UiZoom::setInterfaceFontSize(m_uiFont->currentData().toInt());
    // Размер редактора из диалога — это базовый шрифт; масштаб Ctrl+колесом сбрасываем
    QFont ef = m_editorFamily->currentFont();
    ef.setStyleHint(QFont::Monospace);
    ef.setFixedPitch(true);
    ef.setPointSize(m_editorSize->value());
    TextEditorView::setEditorFont(ef);
    TextEditorView::setZoom(0);
    UiZoom::setPercent(UiZoom::Tree, m_tree->value());
    UiZoom::setPercent(UiZoom::Chat, m_chat->value());
    UiZoom::setPercent(UiZoom::Bottom, m_bottom->value());
    s.setValue(QStringLiteral("editor/caretWidth"), m_caretWidth->value());
    s.setValue(QStringLiteral("editor/caretBlink"), m_caretBlink->isChecked());
    if (m_hooks.apply)
        m_hooks.apply();
    fitToContents();
}

void AccessibilityDialog::fitToContents()
{
    // Шрифт интерфейса мог вырасти — поля не должны сжиматься в старом размере окна
    QTimer::singleShot(0, this, [this] {
        layout()->activate();
        resize(size().expandedTo(sizeHint()));
    });
}

void AccessibilityDialog::restoreDefaults()
{
    QSettings s;
    for (const QString &k : kKeys)
        s.remove(k);
    s.setValue(QStringLiteral("ui/theme"), QStringLiteral("system"));
    if (m_hooks.apply)
        m_hooks.apply();
    load();
    fitToContents();
}

void AccessibilityDialog::reject()
{
    QSettings s;
    for (auto it = m_snapshot.cbegin(); it != m_snapshot.cend(); ++it) {
        if (it.value().isValid())
            s.setValue(it.key(), it.value());
        else
            s.remove(it.key());
    }
    if (m_hooks.setLanguage && s.value(QStringLiteral("ui/language"), QStringLiteral("en")).toString() != m_snapshotLanguage)
        m_hooks.setLanguage(m_snapshotLanguage);
    if (m_hooks.apply)
        m_hooks.apply();
    QDialog::reject();
}

void AccessibilityDialog::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange) {
        retranslate();
        fitToContents();
    }
    QDialog::changeEvent(e);
}
