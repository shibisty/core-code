#pragma once

#include "documentview.h"
#include "theme.h"
#include <QScopedPointer>
#include <QTemporaryDir>

class QsciScintilla;
class QFrame;
class QsciLexer;
class FindBar;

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
    int currentLine() const;        // 1-based
    int lineCount() const;

    // ---- поиск
    void showFind(bool replace);    // Ctrl+F / Ctrl+H: открыть панель поиска
    void findNext(bool backwards);  // F3 / Shift+F3

    // ---- кодировка
    QString encoding() const { return m_encoding; }
    // Перечитать файл в другой кодировке (из своей копии, без сервера). false — отказ пользователя
    bool reopenWithEncoding(const QString &id);
    // Сохранять дальше в другой кодировке (текст не меняется, файл — да)
    void convertToEncoding(const QString &id);
    void showEncodingMenu(const QPoint &globalPos);

    // ---- шрифт и масштаб (общие для всех вкладок)
    static QFont editorFont();
    static void setEditorFont(const QFont &f);
    static int zoom();
    static void setZoom(int level);
    void applyEditorSettings();

    // ---- изменения файла снаружи (на сервере)
    enum class ExternalChange { Modified, Deleted };
    void showExternalChange(ExternalChange kind); // жёлтая полоса над редактором
    void hideExternalChange();
    bool reloadFromBackend(FileBackend *backend) override; // с сохранением строки и прокрутки
    QString editorText() const;

signals:
    void externalReloadRequested();
    void externalCompareRequested();
    void externalKeepRequested();
    void externalSaveRequested();
    void externalCloseRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void loadTextIntoEditor(const QString &localPath, const QString &forcedEncoding = QString());
    bool saveEditorToFile(const QString &localPath);
    void applyLexerForFile(const QString &fileName);
    void styleLexer(QsciLexer *lexer);

    QsciScintilla *m_editor;
    QScopedPointer<QTemporaryDir> m_tempDir; // отдельная временная папка на вкладку — не пересекается с другими открытыми файлами
    QString m_localTempPath;
    bool m_dirty = false;
    bool m_directAccess = false; // true для Local-бэкенда: путь на "сервере" и есть реальный путь на диске
    Theme m_theme;
    QString m_encoding = QStringLiteral("utf-8");
    FindBar *m_findBar = nullptr;
    QFrame *m_changeBar = nullptr;
    class QLabel *m_changeLabel = nullptr;
    QList<class QPushButton *> m_changeButtons;
};
