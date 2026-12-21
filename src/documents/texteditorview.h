#pragma once

#include "documentview.h"
#include "theme.h"
#include <QScopedPointer>
#include <QTemporaryDir>

class QsciScintilla;
class QsciLexer;

// Реализация DocumentView для обычных текстовых файлов — вся логика,
// которая раньше жила прямо в MainWindow: чтение/запись большими файлами
// кусками (без загрузки всего файла в память разом), подсветка синтаксиса
// (~40 лексеров QScintilla), тема, определение/смена стиля переноса строк.
class TextEditorView : public DocumentView
{
    Q_OBJECT
public:
    explicit TextEditorView(QWidget *parent = nullptr);

    bool loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint) override;
    bool saveToBackend(FileBackend *backend, const QString &path) override;
    bool canSave() const override { return true; }
    bool isDirty() const override { return m_dirty; }

    QString statusSummary() const override;
    QString cursorSummary() const override;
    QString eolSummary() const override;
    bool supportsEolMenu() const override { return true; }
    void showEolMenu() override;

    void applyTheme(const Theme &t);

    QString selectedText() const;   // для чата с ИИ
    void goToLine(int line);        // 1-based

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void loadTextIntoEditor(const QString &localPath);
    bool saveEditorToFile(const QString &localPath);
    void applyLexerForFile(const QString &fileName);
    void styleLexer(QsciLexer *lexer);

    QsciScintilla *m_editor;
    QScopedPointer<QTemporaryDir> m_tempDir; // отдельная временная папка на вкладку — не пересекается с другими открытыми файлами
    QString m_localTempPath;
    bool m_dirty = false;
    bool m_directAccess = false; // true для Local-бэкенда: путь на "сервере" и есть реальный путь на диске
    Theme m_theme;
};
