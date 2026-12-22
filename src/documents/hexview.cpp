#include "hexview.h"

#include <QPlainTextEdit>
#include <QVBoxLayout>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QMessageBox>
#include <QFontDatabase>

static constexpr qint64 kHexViewCap = 2 * 1024 * 1024; // показываем первые 2 МБ — см. комментарий в .h

HexView::HexView(QWidget *parent) : DocumentView(parent)
{
    m_text = new QPlainTextEdit(this);
    m_text->setReadOnly(true);
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_text);
}

bool HexView::loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint)
{
    QString localPath;
    if (backend->isDirectAccess()) {
        localPath = path;
    } else {
        static QTemporaryDir *tempDir = nullptr;
        if (!tempDir)
            tempDir = new QTemporaryDir();
        localPath = tempDir->filePath(QFileInfo(path).fileName());

        if (!backend->downloadFile(path, localPath)) {
            if (backend->isConnected()) // обрыв связи — молча: окно переподключится и повторит
                QMessageBox::warning(this, tr("Error"), backend->lastError());
            return false;
        }
    }

    QFile f(localPath);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Error"), tr("Failed to open file for hex view."));
        return false;
    }

    m_fileSize = sizeHint >= 0 ? sizeHint : f.size();
    QByteArray data = f.read(kHexViewCap);
    m_shownBytes = data.size();
    f.close();

    QString out;
    out.reserve(data.size() * 4);
    for (qint64 offset = 0; offset < data.size(); offset += 16) {
        QByteArray line = data.mid(offset, 16);

        out += QString("%1  ").arg(offset, 8, 16, QChar('0')).toUpper();

        QString hexPart, asciiPart;
        for (int i = 0; i < 16; ++i) {
            if (i < line.size()) {
                unsigned char byte = static_cast<unsigned char>(line[i]);
                hexPart += QString("%1 ").arg(byte, 2, 16, QChar('0')).toUpper();
                asciiPart += (byte >= 32 && byte < 127) ? QChar(byte) : QChar('.');
            } else {
                hexPart += "   ";
            }
            if (i == 7)
                hexPart += ' ';
        }
        out += hexPart + " " + asciiPart + "\n";
    }

    if (m_fileSize > kHexViewCap) {
        out += tr("\n--- showing first %1 of %2 bytes (full hex view of large files not yet implemented) ---")
                   .arg(m_shownBytes).arg(m_fileSize);
    }

    m_text->setPlainText(out);
    m_path = path;

    emit statusChanged();
    return true;
}

QString HexView::statusSummary() const
{
    if (m_fileSize > m_shownBytes)
        return tr("%1 bytes (showing first %2)").arg(m_fileSize).arg(m_shownBytes);
    return tr("%1 bytes").arg(m_fileSize);
}
