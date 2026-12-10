#pragma once

#include "documentview.h"

class QLabel;
class QScrollArea;

// Простой просмотр растровых изображений (PNG/JPEG/BMP/GIF/ICO — всё, что
// поддерживает штатный QImage без дополнительных Qt-модулей). Только чтение.
class ImageView : public DocumentView
{
    Q_OBJECT
public:
    explicit ImageView(QWidget *parent = nullptr);

    bool loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint) override;
    QString statusSummary() const override;

private:
    QScrollArea *m_scrollArea;
    QLabel *m_imageLabel;
    QSize m_imageSize;
    QString m_format;
    qint64 m_fileSize = 0;
};
