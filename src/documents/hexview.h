#pragma once

#include "documentview.h"

#include <QAbstractScrollArea>
#include <QFile>
#include <QScopedPointer>

class QTemporaryDir;

// Поле hex-просмотра: рисует только видимые строки и читает с диска только их
// (кэш — блоками по 64 КБ), поэтому размер файла не ограничен.
class HexArea : public QAbstractScrollArea
{
    Q_OBJECT
public:
    explicit HexArea(QWidget *parent = nullptr);

    bool openFile(const QString &localPath); // false — не открылся
    qint64 size() const { return m_size; }
    qint64 cursor() const { return m_cursor; }
    void setCursor(qint64 offset, bool ensureVisible = true);
    int byteAt(qint64 offset);                // -1 — за концом файла
    void applyFont(const QFont &f);

signals:
    void cursorMoved();

protected:
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;

private:
    static constexpr int kBytesPerRow = 16;
    static constexpr qint64 kBlock = 64 * 1024;
    qint64 rowCount() const { return (m_size + kBytesPerRow - 1) / kBytesPerRow; }
    int visibleRows() const;
    void updateScrollBar();
    qint64 offsetAt(const QPoint &pos) const;

    QFile m_file;
    qint64 m_size = 0;
    qint64 m_cursor = 0;
    qint64 m_blockStart = -1;  // кэш: начало блока и его байты
    QByteArray m_block;
    int m_cw = 8, m_ch = 16, m_ascent = 12;
    // Колонки: адрес, 16 байт (с разрывом после 8), ASCII
    int m_hexX = 0, m_asciiX = 0;
};

// Hex-просмотр файла целиком (только чтение)
class HexView : public DocumentView
{
    Q_OBJECT
public:
    explicit HexView(QWidget *parent = nullptr);
    ~HexView() override;

    bool loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint) override;
    QString statusSummary() const override;
    QString cursorSummary() const override;
    void goToOffsetDialog();      // Ctrl+G
    void applyEditorSettings();   // шрифт и масштаб редактора

private:
    HexArea *m_area;
    QScopedPointer<QTemporaryDir> m_tempDir; // своя временная папка на вкладку
};
