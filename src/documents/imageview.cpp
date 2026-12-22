#include "imageview.h"

#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QPixmap>
#include <QImageReader>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QMessageBox>
#include <QApplication>

ImageView::ImageView(QWidget *parent) : DocumentView(parent)
{
    m_imageLabel = new QLabel(this);
    m_imageLabel->setAlignment(Qt::AlignCenter);
    m_imageLabel->setBackgroundRole(QPalette::Base);

    m_scrollArea = new QScrollArea(this);
    m_scrollArea->setWidget(m_imageLabel);
    m_scrollArea->setWidgetResizable(false);
    m_scrollArea->setAlignment(Qt::AlignCenter);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_scrollArea);
}

bool ImageView::loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint)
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

    QImageReader reader(localPath);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull()) {
        QMessageBox::warning(this, tr("Error"),
            tr("Could not display this image: %1").arg(reader.errorString()));
        return false;
    }

    QPixmap pix = QPixmap::fromImage(image);
    m_imageLabel->setPixmap(pix);
    m_imageLabel->resize(pix.size());

    m_imageSize = image.size();
    m_format = QFileInfo(path).suffix().toUpper();
    m_fileSize = sizeHint >= 0 ? sizeHint : QFileInfo(localPath).size();
    m_path = path;

    emit statusChanged();
    return true;
}

QString ImageView::statusSummary() const
{
    QString sizeStr = m_fileSize >= 1024 * 1024
        ? tr("%1 MB").arg(m_fileSize / (1024.0 * 1024.0), 0, 'f', 1)
        : tr("%1 KB").arg(m_fileSize / 1024.0, 0, 'f', 1);
    return tr("%1×%2  %3  %4").arg(m_imageSize.width()).arg(m_imageSize.height()).arg(m_format, sizeStr);
}
