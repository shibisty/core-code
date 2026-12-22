#include "uizoom.h"

#include "texteditorview.h"

#include <QApplication>
#include <QHash>
#include <QSettings>
#include <QWidget>

namespace UiZoom {

static QFont &systemFont()
{
    static QFont f;
    return f;
}
static bool g_systemFontSet = false;

static QString key(Area area)
{
    switch (area) {
    case Tree: return QStringLiteral("zoom/tree");
    case Chat: return QStringLiteral("zoom/chat");
    case Bottom: return QStringLiteral("zoom/bottom");
    case Center: break;
    }
    return QString();
}

int percent(Area area)
{
    if (area == Center)
        return qRound(factor(Center) * 100);
    return qBound(50, QSettings().value(key(area), 100).toInt(), 300);
}

void setPercent(Area area, int p)
{
    if (area == Center)
        return; // центр — через TextEditorView::setZoom
    QSettings().setValue(key(area), qBound(50, p, 300));
}

double factor(Area area)
{
    if (area == Center) {
        const double base = TextEditorView::editorFont().pointSizeF();
        return base > 0 ? qMax(0.3, (base + TextEditorView::zoom()) / base) : 1.0;
    }
    return percent(area) / 100.0;
}

QString areaName(Area area)
{
    switch (area) {
    case Tree: return QCoreApplication::translate("UiZoom", "File tree");
    case Chat: return QCoreApplication::translate("UiZoom", "Right panel");
    case Bottom: return QCoreApplication::translate("UiZoom", "Bottom panel");
    case Center: return QCoreApplication::translate("UiZoom", "Editor");
    }
    return QString();
}

int interfaceFontSize()
{
    return QSettings().value(QStringLiteral("ui/fontSize"), 0).toInt();
}

void setInterfaceFontSize(int pt)
{
    QSettings().setValue(QStringLiteral("ui/fontSize"), pt <= 0 ? 0 : qBound(7, pt, 32));
}

void rememberSystemFont(const QFont &f)
{
    if (!g_systemFontSet) {
        systemFont() = f;
        g_systemFontSet = true;
    }
}

QFont interfaceFont()
{
    QFont f = g_systemFontSet ? systemFont() : QApplication::font();
    if (const int pt = interfaceFontSize(); pt > 0)
        f.setPointSizeF(pt);
    return f;
}

QFont scaled(const QFont &base, double k)
{
    QFont f = base;
    if (base.pointSizeF() > 0)
        f.setPointSizeF(qMax(5.0, base.pointSizeF() * k));
    else if (base.pixelSize() > 0)
        f.setPixelSize(qMax(6, qRound(base.pixelSize() * k)));
    return f;
}

int caretWidth()
{
    return qBound(1, QSettings().value(QStringLiteral("editor/caretWidth"), 1).toInt(), 4);
}

bool caretBlink()
{
    return QSettings().value(QStringLiteral("editor/caretBlink"), true).toBool();
}

static const char *const kFontClasses[] = {
    "QMenu", "QMenuBar", "QMessageBox", "QTipLabel", "QStatusBar", "QHeaderView", "QLabel", "QPushButton",
    "QToolButton", "QCheckBox", "QRadioButton", "QComboBox", "QComboMenuItem", "QAbstractItemView",
    "QLineEdit", "QTextEdit", "QTabBar", "QGroupBox", "QDockWidgetTitle",
};

void applyInterfaceFont()
{
    static QHash<QString, QFont> original; // шрифты платформы до первой смены
    static bool saved = false;
    if (!saved) {
        for (const char *cls : kFontClasses)
            original.insert(QString::fromLatin1(cls), QApplication::font(cls));
        saved = true;
    }
    const int pt = interfaceFontSize();
    QApplication::setFont(interfaceFont());
    for (const char *cls : kFontClasses) {
        QFont f = original.value(QString::fromLatin1(cls));
        if (pt > 0)
            f.setPointSizeF(pt);
        QApplication::setFont(f, cls);
    }
}

void applyFontTree(QWidget *root, const QFont &font)
{
    static const char *kProp = "_cc_areaFont";
    root->setFont(font);
    root->setProperty(kProp, true);
    const QList<QWidget *> children = root->findChildren<QWidget *>();
    for (QWidget *w : children) {
        // Свой шрифт задан кодом виджета (терминал, diff, QScintilla) — не трогаем
        if (w->testAttribute(Qt::WA_SetFont) && !w->property(kProp).toBool())
            continue;
        if (w->inherits("QsciScintilla"))
            continue;
        w->setFont(font);
        w->setProperty(kProp, true);
    }
}

} // namespace UiZoom
