#include "hexview.h"

#include "texteditorview.h"

#include <QFileInfo>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMessageBox>
#include <QPainter>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QVBoxLayout>

// ---------------------------------------------------------------------
// HexArea
// ---------------------------------------------------------------------

HexArea::HexArea(QWidget *parent) : QAbstractScrollArea(parent)
{
    // Stays left-to-right when the interface is mirrored (Arabic, Persian, Urdu…)
    setLayoutDirection(Qt::LeftToRight);
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setCursor(Qt::IBeamCursor);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, viewport(), qOverload<>(&QWidget::update));
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, viewport(), qOverload<>(&QWidget::update));
    applyFont(font());
}

void HexArea::applyFont(const QFont &f)
{
    setFont(f);
    const QFontMetrics fm(f);
    m_cw = qMax(1, fm.horizontalAdvance(QLatin1Char('0')));
    m_ch = fm.height();
    m_ascent = fm.ascent();
    m_hexX = m_cw * 11;                                   // "0000000000 " — 10 цифр адреса
    m_asciiX = m_hexX + m_cw * (kBytesPerRow * 3 + 2);    // 16 × "FF " и разрыв
    updateScrollBar();
    viewport()->update();
}

bool HexArea::openFile(const QString &localPath)
{
    m_file.close();
    m_file.setFileName(localPath);
    if (!m_file.open(QIODevice::ReadOnly))
        return false;
    m_size = m_file.size();
    m_blockStart = -1;
    m_cursor = 0;
    updateScrollBar();
    verticalScrollBar()->setValue(0);
    viewport()->update();
    emit cursorMoved();
    return true;
}

int HexArea::byteAt(qint64 offset)
{
    if (offset < 0 || offset >= m_size)
        return -1;
    if (m_blockStart < 0 || offset < m_blockStart || offset >= m_blockStart + m_block.size()) {
        m_blockStart = (offset / kBlock) * kBlock;
        m_file.seek(m_blockStart);
        m_block = m_file.read(kBlock);
        if (offset >= m_blockStart + m_block.size())
            return -1;
    }
    return static_cast<unsigned char>(m_block.at(int(offset - m_blockStart)));
}

int HexArea::visibleRows() const
{
    return qMax(1, viewport()->height() / qMax(1, m_ch));
}

void HexArea::updateScrollBar()
{
    // Строк может быть больше, чем вмещает int — для файлов > 32 ГБ шаг прокрутки крупнее
    const qint64 rows = rowCount();
    const qint64 maxTop = qMax<qint64>(0, rows - visibleRows());
    verticalScrollBar()->setRange(0, int(qMin<qint64>(maxTop, INT_MAX)));
    verticalScrollBar()->setPageStep(visibleRows());
    const int contentW = m_asciiX + m_cw * (kBytesPerRow + 1);
    horizontalScrollBar()->setRange(0, qMax(0, contentW - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
}

void HexArea::resizeEvent(QResizeEvent *e)
{
    QAbstractScrollArea::resizeEvent(e);
    updateScrollBar();
}

void HexArea::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    const QPalette pal = palette();
    p.fillRect(viewport()->rect(), pal.color(QPalette::Base));
    p.setFont(font());
    const int dx = -horizontalScrollBar()->value();
    const qint64 top = verticalScrollBar()->value();
    const int rows = visibleRows() + 1;
    const QColor addr = pal.color(QPalette::Disabled, QPalette::Text);
    const QColor text = pal.color(QPalette::Text);
    const QColor dim = pal.color(QPalette::PlaceholderText);
    const QColor selBg = pal.color(QPalette::Highlight);
    const QColor selFg = pal.color(QPalette::HighlightedText);
    // Полоса-разделитель ASCII
    p.setPen(pal.color(QPalette::Mid));
    p.drawLine(dx + m_asciiX - m_cw, 0, dx + m_asciiX - m_cw, viewport()->height());

    for (int r = 0; r < rows; ++r) {
        const qint64 row = top + r;
        const qint64 base = row * kBytesPerRow;
        if (base >= m_size)
            break;
        const int y = r * m_ch;
        p.setPen(addr);
        p.drawText(dx, y + m_ascent, QStringLiteral("%1").arg(base, 10, 16, QLatin1Char('0')).toUpper());
        for (int i = 0; i < kBytesPerRow; ++i) {
            const qint64 off = base + i;
            const int b = byteAt(off);
            if (b < 0)
                break;
            const int hx = dx + m_hexX + m_cw * (i * 3 + (i >= 8 ? 1 : 0));
            const int ax = dx + m_asciiX + m_cw * i;
            const bool cur = off == m_cursor;
            if (cur) {
                p.fillRect(QRect(hx - 1, y, m_cw * 2 + 2, m_ch), selBg);
                p.fillRect(QRect(ax, y, m_cw, m_ch), hasFocus() ? selBg : pal.color(QPalette::Mid));
            }
            p.setPen(cur ? selFg : (b == 0 ? dim : text));
            p.drawText(hx, y + m_ascent, QStringLiteral("%1").arg(b, 2, 16, QLatin1Char('0')).toUpper());
            const QChar c = (b >= 32 && b < 127) ? QChar(b) : QChar(QLatin1Char('.'));
            p.setPen(cur ? selFg : ((b >= 32 && b < 127) ? text : dim));
            p.drawText(ax, y + m_ascent, QString(c));
        }
    }
}

qint64 HexArea::offsetAt(const QPoint &pos) const
{
    const int x = pos.x() + horizontalScrollBar()->value();
    const qint64 row = verticalScrollBar()->value() + pos.y() / qMax(1, m_ch);
    int col = -1;
    if (x >= m_asciiX && x < m_asciiX + m_cw * kBytesPerRow) {
        col = (x - m_asciiX) / m_cw;
    } else if (x >= m_hexX && x < m_asciiX - m_cw) {
        int rel = (x - m_hexX) / m_cw;
        if (rel >= 8 * 3)
            rel -= 1; // разрыв после восьмого байта
        col = qBound(0, rel / 3, kBytesPerRow - 1);
    }
    if (col < 0)
        return -1;
    const qint64 off = row * kBytesPerRow + col;
    return off < m_size ? off : -1;
}

void HexArea::mousePressEvent(QMouseEvent *e)
{
    const qint64 off = offsetAt(e->position().toPoint());
    if (off >= 0)
        setCursor(off, false);
    QAbstractScrollArea::mousePressEvent(e);
}

void HexArea::setCursor(qint64 offset, bool ensure)
{
    if (m_size <= 0)
        return;
    m_cursor = qBound<qint64>(0, offset, m_size - 1);
    if (ensure) {
        const qint64 row = m_cursor / kBytesPerRow;
        const qint64 top = verticalScrollBar()->value();
        if (row < top)
            verticalScrollBar()->setValue(int(qMin<qint64>(row, INT_MAX)));
        else if (row >= top + visibleRows())
            verticalScrollBar()->setValue(int(qMin<qint64>(row - visibleRows() + 1, INT_MAX)));
    }
    viewport()->update();
    emit cursorMoved();
}

void HexArea::keyPressEvent(QKeyEvent *e)
{
    const bool ctrl = e->modifiers() & Qt::ControlModifier;
    const qint64 page = qint64(visibleRows()) * kBytesPerRow;
    switch (e->key()) {
    case Qt::Key_Left: setCursor(m_cursor - 1); return;
    case Qt::Key_Right: setCursor(m_cursor + 1); return;
    case Qt::Key_Up: setCursor(m_cursor - kBytesPerRow); return;
    case Qt::Key_Down: setCursor(m_cursor + kBytesPerRow); return;
    case Qt::Key_PageUp: setCursor(m_cursor - page); return;
    case Qt::Key_PageDown: setCursor(m_cursor + page); return;
    case Qt::Key_Home: setCursor(ctrl ? 0 : m_cursor - m_cursor % kBytesPerRow); return;
    case Qt::Key_End: setCursor(ctrl ? m_size - 1 : m_cursor - m_cursor % kBytesPerRow + kBytesPerRow - 1); return;
    default: break;
    }
    QAbstractScrollArea::keyPressEvent(e);
}

// ---------------------------------------------------------------------
// HexView
// ---------------------------------------------------------------------

HexView::HexView(QWidget *parent) : DocumentView(parent)
{
    m_area = new HexArea(this);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_area);
    connect(m_area, &HexArea::cursorMoved, this, &DocumentView::statusChanged);
    applyEditorSettings();
}

HexView::~HexView() = default;

void HexView::applyEditorSettings()
{
    QFont f = TextEditorView::editorFont();
    f.setPointSizeF(qMax(5.0, f.pointSizeF() + TextEditorView::zoom()));
    m_area->applyFont(f);
}

bool HexView::loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint)
{
    Q_UNUSED(sizeHint)
    QString localPath;
    if (backend->isDirectAccess()) {
        localPath = path;
    } else {
        if (!m_tempDir)
            m_tempDir.reset(new QTemporaryDir());
        localPath = m_tempDir->filePath(QFileInfo(path).fileName());
        if (!backend->downloadFile(path, localPath)) {
            if (backend->isConnected()) // обрыв связи — молча: окно переподключится и повторит
                QMessageBox::warning(this, tr("Error"), backend->lastError());
            return false;
        }
    }
    if (!m_area->openFile(localPath)) {
        QMessageBox::warning(this, tr("Error"), tr("Failed to open file for hex view."));
        return false;
    }
    m_path = path;
    emit statusChanged();
    return true;
}

QString HexView::statusSummary() const
{
    return tr("%1 bytes").arg(QLocale().toString(m_area->size()));
}

QString HexView::cursorSummary() const
{
    if (m_area->size() <= 0)
        return QString();
    const qint64 off = m_area->cursor();
    const int b = const_cast<HexArea *>(m_area)->byteAt(off);
    QString ch = (b >= 32 && b < 127) ? QStringLiteral(" '%1'").arg(QChar(b)) : QString();
    return tr("Offset: 0x%1 (%2)  Byte: 0x%3 = %4%5")
        .arg(QString::number(off, 16).toUpper(), QLocale().toString(off),
             QStringLiteral("%1").arg(b, 2, 16, QLatin1Char('0')).toUpper())
        .arg(b)
        .arg(ch);
}

void HexView::goToOffsetDialog()
{
    bool ok = false;
    const QString text = QInputDialog::getText(this, tr("Go to Offset"),
        tr("Offset (decimal, or hex with 0x):"), QLineEdit::Normal,
        QStringLiteral("0x%1").arg(QString::number(m_area->cursor(), 16).toUpper()), &ok).trimmed();
    if (!ok || text.isEmpty())
        return;
    qint64 off = 0;
    bool parsed = false;
    if (text.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        off = text.mid(2).toLongLong(&parsed, 16);
    else
        off = text.toLongLong(&parsed, 10);
    if (!parsed || off < 0 || off >= m_area->size()) {
        QMessageBox::warning(this, tr("Go to Offset"), tr("The file has %1 bytes.").arg(m_area->size()));
        return;
    }
    m_area->setCursor(off);
    m_area->setFocus();
}
