#pragma once

#include "documentview.h"

class QPlainTextEdit;

// Простой hex-просмотрщик (только чтение, v1). Для очень больших файлов
// показывает только начало с явной пометкой об этом — полноценная постраничная
// прокрутка по всему файлу больше нескольких МБ пока не реализована,
// это следующий шаг развития (см. README в корне проекта).
class HexView : public DocumentView
{
    Q_OBJECT
public:
    explicit HexView(QWidget *parent = nullptr);

    bool loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint) override;
    QString statusSummary() const override;

private:
    QPlainTextEdit *m_text;
    qint64 m_fileSize = 0;
    qint64 m_shownBytes = 0;
};
