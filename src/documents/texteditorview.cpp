#include "texteditorview.h"
#include "uizoom.h"
#include <QFrame>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>

#include <QVBoxLayout>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QTemporaryDir>
#include <QApplication>
#include <QMessageBox>
#include <QProgressDialog>
#include <QMenu>
#include <QActionGroup>
#include <QCursor>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QEvent>
#include <climits>
#include <QFontDatabase>
#include <QInputDialog>
#include <QSettings>
#include "findbar.h"
#include "textcodec.h"

#include <Qsci/qsciscintilla.h>
#include <Qsci/qscicommand.h>
#include <Qsci/qscicommandset.h>
#include <Qsci/qsciscintillabase.h>
// Если сборка упадёт на каком-то конкретном заголовке ниже (значит в вашей
// версии QScintilla этот лексер не установлен как публичный) — просто
// удалите этот #include и соответствующую ветку if в applyLexerForFile(),
// остальные лексеры продолжат работать без изменений.
#include <Qsci/qscilexercpp.h>
#include <Qsci/qscilexercsharp.h>
#include <Qsci/qscilexerjava.h>
#include <Qsci/qscilexerpython.h>
#include <Qsci/qscilexerjavascript.h>
#include <Qsci/qscilexerhtml.h>
#include <Qsci/qscilexerxml.h>
#include <Qsci/qscilexerjson.h>
#include <Qsci/qscilexercss.h>
#include <Qsci/qscilexerbash.h>
#include <Qsci/qscilexerbatch.h>
#include <Qsci/qscilexermakefile.h>
#include <Qsci/qscilexersql.h>
#include <Qsci/qscilexeryaml.h>
#include <Qsci/qscilexercmake.h>
#include <Qsci/qscilexercoffeescript.h>
#include <Qsci/qscilexerd.h>
#include <Qsci/qscilexerdiff.h>
#include <Qsci/qscilexerfortran.h>
#include <Qsci/qscilexerfortran77.h>
#include <Qsci/qscilexeridl.h>
#include <Qsci/qscilexerlua.h>
#include <Qsci/qscilexermarkdown.h>
#include <Qsci/qscilexermatlab.h>
#include <Qsci/qscilexerpascal.h>
#include <Qsci/qscilexerperl.h>
#include <Qsci/qscilexerpostscript.h>
#include <Qsci/qscilexerpov.h>
#include <Qsci/qscilexerproperties.h>
#include <Qsci/qscilexerruby.h>
#include <Qsci/qscilexerspice.h>
#include <Qsci/qscilexertcl.h>
#include <Qsci/qscilexertex.h>
#include <Qsci/qscilexerverilog.h>
#include <Qsci/qscilexervhdl.h>
#include <Qsci/qscilexeravs.h>
#include <Qsci/qscilexeredifact.h>
#include <Qsci/qscilexerpo.h>
#include <Qsci/qscilexerintelhex.h>
#include <Qsci/qscilexersrec.h>
#include <Qsci/qscilexertekhex.h>
#include <Qsci/qscilexernasm.h>

// Файлы больше этого порога открываются без подсветки синтаксиса (лексер
// на гигабайтах текста намертво подвешивает интерфейс) и с прогресс-баром
// при скачивании/сохранении.
static constexpr qint64 kLargeFileThreshold = 15LL * 1024 * 1024; // 15 МБ

// Определяет стиль переноса строк по образцу байтов (например, первому куску
// прочитанного файла) — считает вхождения каждого варианта и выбирает
// самый частый.
static QsciScintilla::EolMode detectEolMode(const QByteArray &sample)
{
    int crlf = 0, lfOnly = 0, crOnly = 0;
    for (int i = 0; i < sample.size(); ++i) {
        if (sample[i] == '\r') {
            if (i + 1 < sample.size() && sample[i + 1] == '\n') {
                ++crlf;
                ++i;
            } else {
                ++crOnly;
            }
        } else if (sample[i] == '\n') {
            ++lfOnly;
        }
    }
    if (crlf >= lfOnly && crlf >= crOnly)
        return QsciScintilla::EolWindows;
    if (crOnly > lfOnly)
        return QsciScintilla::EolMac;
    return QsciScintilla::EolUnix;
}

static QString eolModeLabel(QsciScintilla::EolMode mode)
{
    switch (mode) {
    case QsciScintilla::EolWindows: return QStringLiteral("CRLF");
    case QsciScintilla::EolMac:     return QStringLiteral("CR");
    case QsciScintilla::EolUnix:
    default:                        return QStringLiteral("LF");
    }
}

TextEditorView::TextEditorView(QWidget *parent) : DocumentView(parent)
{
    m_editor = new QsciScintilla(this);
    // Stays left-to-right when the interface is mirrored (Arabic, Persian, Urdu…)
    m_editor->setLayoutDirection(Qt::LeftToRight);
    m_editor->setUtf8(true);
    // Сочетания, которые QScintilla забирает себе, а в окне они заняты командами:
    // Ctrl+\ — «разделить панель», Ctrl+G/H/F, Ctrl+Q и пр. уже свободны
    if (QsciCommandSet *cmds = m_editor->standardCommands()) {
        for (QsciCommand *c : cmds->commands()) {
            const int k = c->key(), alt = c->alternateKey();
            for (int bad : {QKeyCombination(Qt::CTRL, Qt::Key_Backslash).toCombined(),
                            QKeyCombination(Qt::CTRL | Qt::SHIFT, Qt::Key_Backslash).toCombined()}) {
                if (k == bad)
                    c->setKey(0);
                if (alt == bad)
                    c->setAlternateKey(0);
            }
        }
    }
    m_editor->setMarginType(0, QsciScintilla::NumberMargin);
    m_editor->setMarginWidth(0, "0000");
    m_editor->setBraceMatching(QsciScintilla::SloppyBraceMatch);
    m_editor->setAutoIndent(true);
    m_editor->setIndentationsUseTabs(false);
    m_editor->setTabWidth(4);
    m_editor->setCaretLineVisible(true);

    m_findBar = new FindBar(m_editor, this);

    // Полоса «файл изменён на сервере» — над редактором, скрыта, пока не нужна
    m_changeBar = new QFrame(this);
    m_changeBar->setObjectName(QStringLiteral("changeBar"));
    // Свои цвета, не из темы: заметна и читается в любой, включая контрастные
    m_changeBar->setStyleSheet(QStringLiteral(
        "#changeBar { background:#fff4ce; border-bottom:1px solid #d6b656; }"
        "#changeBar QLabel { color:#3b2f00; background:transparent; }"
        "#changeBar QPushButton { color:#1c1c1e; background:#ffffff; border:1px solid #b89b3e; padding:2px 10px; }"
        "#changeBar QPushButton:hover { background:#fff9e0; }"));
    auto *barLay = new QHBoxLayout(m_changeBar);
    barLay->setContentsMargins(8, 4, 8, 4);
    m_changeLabel = new QLabel(m_changeBar);
    m_changeLabel->setWordWrap(true);
    barLay->addWidget(m_changeLabel, 1);
    m_changeBar->hide();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_changeBar);
    layout->addWidget(m_editor, 1);
    layout->addWidget(m_findBar);
    applyEditorSettings();

    connect(m_editor, &QsciScintilla::textChanged, this, [this]() {
        m_dirty = true;
        emit dirtyChanged(true);
        emit statusChanged();
    });
    connect(m_editor, &QsciScintilla::cursorPositionChanged, this, [this](int, int) {
        emit statusChanged();
    });

    // Дополнительная подстраховка: клики мышью физически приходят в
    // viewport() (QsciScintilla — это QAbstractScrollArea), поэтому фильтр
    // нужен и на нём, и на самом редакторе (клавиатурные события — на нём).
    m_editor->installEventFilter(this);
    m_editor->viewport()->installEventFilter(this);
}

bool TextEditorView::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_editor || watched == m_editor->viewport()) {
        if (event->type() == QEvent::MouseButtonPress ||
            event->type() == QEvent::MouseButtonRelease ||
            event->type() == QEvent::KeyRelease ||
            event->type() == QEvent::Wheel) {
            emit statusChanged();
        }
    }
    return DocumentView::eventFilter(watched, event);
}

bool TextEditorView::loadFromBackend(FileBackend *backend, const QString &path, qint64 sizeHint)
{
    m_directAccess = backend->isDirectAccess();
    QString localPath;

    if (m_directAccess) {
        // Локальная папка — файл на диске и есть "путь на сервере",
        // редактируем его прямо на месте, без временной копии.
        localPath = path;
    } else {
        if (!m_tempDir)
            m_tempDir.reset(new QTemporaryDir());
        localPath = m_tempDir->filePath(QFileInfo(path).fileName());

        bool cancelled = false;
        QProgressDialog *progress = nullptr;
        if (sizeHint > kLargeFileThreshold) {
            progress = new QProgressDialog(tr("Downloading %1...").arg(QFileInfo(path).fileName()),
                                            tr("Cancel"), 0, int(qMin(sizeHint / 1024, qint64(INT_MAX))), this);
            progress->setWindowModality(Qt::WindowModal);
            progress->setMinimumDuration(500);
        }

        bool downloadOk = backend->downloadFile(path, localPath,
            [&](qint64 done) {
                if (progress) {
                    progress->setValue(int(qMin(done / 1024, qint64(INT_MAX))));
                    QApplication::processEvents();
                }
            },
            [&]() -> bool {
                if (progress) QApplication::processEvents();
                return progress && progress->wasCanceled();
            });

        if (progress) {
            cancelled = progress->wasCanceled();
            progress->close();
            progress->deleteLater();
        }

        if (!downloadOk) {
            if (!cancelled && backend->isConnected()) // обрыв связи — молча: окно переподключится и повторит
                QMessageBox::warning(this, tr("Error"), backend->lastError());
            return false;
        }
    }

    loadTextIntoEditor(localPath);
    m_editor->setEnabled(true);

    // Подсветку синтаксиса включаем только для файлов разумного размера —
    // на гигабайтах лексер будет пытаться разобрать всё сразу и подвесит UI.
    if (sizeHint <= kLargeFileThreshold)
        applyLexerForFile(path);
    else
        m_editor->setLexer(nullptr);

    m_path = path;
    m_localTempPath = localPath;
    m_dirty = false;
    emit dirtyChanged(false);
    emit statusChanged();
    return true;
}

bool TextEditorView::saveToBackend(FileBackend *backend, const QString &path)
{
    QString localPath;
    if (m_directAccess) {
        localPath = path; // локальная папка — пишем сразу в целевой файл
    } else {
        if (!m_tempDir)
            m_tempDir.reset(new QTemporaryDir());
        localPath = m_tempDir->filePath(QFileInfo(path).fileName());
    }

    if (!saveEditorToFile(localPath)) {
        QMessageBox::warning(this, tr("Error"), tr("Failed to write the temporary file."));
        return false;
    }

    m_localTempPath = localPath;
    m_path = path;

    if (m_directAccess) {
        m_dirty = false;
        emit dirtyChanged(false);
        emit statusChanged();
        return true;
    }

    qint64 fileSize = QFileInfo(localPath).size();
    QProgressDialog *progress = nullptr;
    if (fileSize > kLargeFileThreshold) {
        progress = new QProgressDialog(tr("Uploading %1...").arg(QFileInfo(path).fileName()),
                                        tr("Cancel"), 0, int(qMin(fileSize / 1024, qint64(INT_MAX))), this);
        progress->setWindowModality(Qt::WindowModal);
        progress->setMinimumDuration(500);
    }

    bool cancelled = false;
    bool uploadOk = backend->uploadFile(localPath, path,
        [&](qint64 done) {
            if (progress) {
                progress->setValue(int(qMin(done / 1024, qint64(INT_MAX))));
                QApplication::processEvents();
            }
        },
        [&]() -> bool {
            if (progress) QApplication::processEvents();
            return progress && progress->wasCanceled();
        });

    if (progress) {
        cancelled = progress->wasCanceled();
        progress->close();
        progress->deleteLater();
    }

    if (!uploadOk) {
        if (!cancelled && backend->isConnected()) // обрыв связи — молча: окно переподключится и повторит
            QMessageBox::warning(this, tr("Upload Error"), backend->lastError());
        return false;
    }

    m_dirty = false;
    emit dirtyChanged(false);
    emit statusChanged();
    return true;
}

void TextEditorView::loadTextIntoEditor(const QString &localPath, const QString &forcedEncoding)
{
    // Грузим содержимое кусками через append() — каждый кусок конвертируется
    // в QString только сам по себе (4 МБ за раз), а не весь файл целиком.
    // На файле в несколько ГБ это на порядки экономнее по памяти, чем
    // readAll() + setText() на весь документ разом.
    m_editor->clear();
    m_editor->setUpdatesEnabled(false); // не перерисовываем на каждый кусок — иначе загрузка тормозит
    m_editor->blockSignals(true); // не даём textChanged пометить документ как "изменён" во время загрузки

    QFile f(localPath);
    if (!f.open(QIODevice::ReadOnly)) {
        m_editor->setUpdatesEnabled(true);
        m_editor->blockSignals(false);
        QMessageBox::warning(this, tr("Error"), tr("Failed to read the temporary file copy."));
        return;
    }

    const qint64 chunkSize = 4 * 1024 * 1024; // 4 МБ за раз
    qint64 processed = 0;
    QProgressDialog *progress = nullptr;
    qint64 fileSize = f.size();
    if (fileSize > kLargeFileThreshold) {
        progress = new QProgressDialog(tr("Loading file into editor..."), tr("Cancel"), 0,
                                        int(qMin(fileSize / 1024, qint64(INT_MAX))), this);
        progress->setWindowModality(Qt::WindowModal);
        progress->setMinimumDuration(500);
    }

    bool cancelled = false;
    bool eolDetected = false;
    // Кодировка — по первым 64 КБ (BOM, корректный UTF-8, иначе угадываем однобайтовую)
    m_encoding = forcedEncoding.isEmpty() ? TextCodec::detect(f.peek(64 * 1024)) : forcedEncoding;
    TextCodec::Decoder decoder(m_encoding);
    bool first = true;
    while (!f.atEnd()) {
        QByteArray chunk = f.read(chunkSize);
        if (first) {
            chunk.remove(0, TextCodec::bomLength(chunk, m_encoding));
            first = false;
        }
        const QString text = decoder.decode(chunk);
        if (!eolDetected) {
            // Определяем стиль переноса строк по первому куску файла — этого
            // достаточно, файлы почти никогда не смешивают стили построчно.
            m_editor->setEolMode(detectEolMode(text.left(1024 * 1024).toUtf8()));
            eolDetected = true;
        }
        m_editor->append(text);
        processed += chunk.size();
        if (progress) {
            progress->setValue(int(qMin(processed / 1024, qint64(INT_MAX))));
            QApplication::processEvents(); // не даём UI "залипнуть" на время загрузки
            if (progress->wasCanceled()) {
                cancelled = true;
                break;
            }
        }
    }
    f.close();

    m_editor->setUpdatesEnabled(true);
    m_editor->blockSignals(false);
    m_editor->SendScintilla(QsciScintillaBase::SCI_EMPTYUNDOBUFFER);
    m_editor->setCursorPosition(0, 0);

    if (progress) {
        progress->close();
        progress->deleteLater();
    }

    if (cancelled) {
        m_editor->clear();
    }
}

bool TextEditorView::saveEditorToFile(const QString &localPath)
{
    // Пишем построчно через text(line) вместо editor->text() на весь документ —
    // так на диске никогда не оказывается больше одной строки в памяти разом
    // (кроме случаев с аномально длинными отдельными строками).
    QFile f(localPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;

    int totalLines = m_editor->lines();
    QProgressDialog *progress = nullptr;
    if (totalLines > 50000) {
        progress = new QProgressDialog(tr("Writing file..."), tr("Cancel"), 0, totalLines, this);
        progress->setWindowModality(Qt::WindowModal);
        progress->setMinimumDuration(500);
    }

    bool ok = true;
    const QByteArray bom = TextCodec::bom(m_encoding);
    if (!bom.isEmpty() && f.write(bom) != bom.size())
        ok = false;
    bool lossy = false;
    for (int i = 0; ok && i < totalLines; ++i) {
        QByteArray lineBytes = TextCodec::encode(m_editor->text(i), m_encoding, &lossy); // включает символ(ы) конца строки
        if (f.write(lineBytes) != lineBytes.size()) {
            ok = false;
            break;
        }
        if (progress && (i % 2000 == 0)) {
            progress->setValue(i);
            QApplication::processEvents();
            if (progress->wasCanceled()) {
                ok = false;
                break;
            }
        }
    }

    if (progress) {
        progress->close();
        progress->deleteLater();
    }

    f.close();
    if (ok && lossy)
        QMessageBox::warning(this, tr("Encoding"),
                             tr("Some characters cannot be stored in %1 and were saved as “?”. "
                                "Use UTF-8 to keep them (status bar → encoding).").arg(TextCodec::label(m_encoding)));
    return ok;
}

void TextEditorView::applyLexerForFile(const QString &fileName)
{
    QString ext = QFileInfo(fileName).suffix().toLower();
    QString base = QFileInfo(fileName).fileName().toLower();
    QsciLexer *lexer = nullptr;

    // ---- по имени файла целиком (без расширения либо со спец. именем) ----
    if (base == "makefile" || base == "gnumakefile")
        lexer = new QsciLexerMakefile(m_editor);
    else if (base == "cmakelists.txt")
        lexer = new QsciLexerCMake(m_editor);

    // ---- C-семейство ----
    else if (ext == "c" || ext == "h" || ext == "cpp" || ext == "hpp" || ext == "cc" ||
             ext == "cxx" || ext == "hh" || ext == "hxx" || ext == "inl" || ext == "ipp")
        lexer = new QsciLexerCPP(m_editor);
    else if (ext == "cs")
        lexer = new QsciLexerCSharp(m_editor);
    else if (ext == "java")
        lexer = new QsciLexerJava(m_editor);

    // ---- скриптовые/веб языки ----
    else if (ext == "py" || ext == "pyw" || ext == "pyi")
        lexer = new QsciLexerPython(m_editor);
    else if (ext == "js" || ext == "mjs" || ext == "cjs" || ext == "jsx" ||
             ext == "ts" || ext == "tsx")
        lexer = new QsciLexerJavaScript(m_editor); // отдельного TS-лексера в QScintilla нет, JS достаточно близок
    else if (ext == "html" || ext == "htm" || ext == "xhtml" || ext == "vue" || ext == "svelte")
        lexer = new QsciLexerHTML(m_editor);
    else if (ext == "css" || ext == "scss" || ext == "less")
        lexer = new QsciLexerCSS(m_editor);
    else if (ext == "php")
        lexer = new QsciLexerHTML(m_editor); // PHP встроен в HTML-лексер Scintilla (смешанный режим)
    else if (ext == "lua")
        lexer = new QsciLexerLua(m_editor);
    else if (ext == "rb" || ext == "rbw" || ext == "gemspec")
        lexer = new QsciLexerRuby(m_editor);
    else if (ext == "pl" || ext == "pm" || ext == "pod")
        lexer = new QsciLexerPerl(m_editor);
    else if (ext == "coffee")
        lexer = new QsciLexerCoffeeScript(m_editor);
    else if (ext == "tcl" || ext == "tk")
        lexer = new QsciLexerTCL(m_editor);

    // ---- данные / разметка ----
    else if (ext == "xml" || ext == "xsd" || ext == "xsl" || ext == "xslt" ||
             ext == "svg" || ext == "rss" || ext == "atom" || ext == "plist" ||
             ext == "csproj" || ext == "vcxproj")
        lexer = new QsciLexerXML(m_editor);
    else if (ext == "json" || ext == "jsonc" || ext == "webmanifest")
        lexer = new QsciLexerJSON(m_editor);
    else if (ext == "yml" || ext == "yaml")
        lexer = new QsciLexerYAML(m_editor);
    else if (ext == "md" || ext == "markdown")
        lexer = new QsciLexerMarkdown(m_editor);
    else if (ext == "ini" || ext == "cfg" || ext == "conf" || ext == "properties" ||
             ext == "toml" || ext == "env")
        lexer = new QsciLexerProperties(m_editor);
    else if (ext == "po" || ext == "pot")
        lexer = new QsciLexerPO(m_editor);
    else if (ext == "diff" || ext == "patch")
        lexer = new QsciLexerDiff(m_editor);

    // ---- shell / сборка ----
    else if (ext == "sh" || ext == "bash" || ext == "zsh" || ext == "ksh")
        lexer = new QsciLexerBash(m_editor);
    else if (ext == "bat" || ext == "cmd")
        lexer = new QsciLexerBatch(m_editor);
    else if (ext == "mak" || ext == "mk")
        lexer = new QsciLexerMakefile(m_editor);
    else if (ext == "cmake")
        lexer = new QsciLexerCMake(m_editor);

    // ---- базы данных ----
    else if (ext == "sql")
        lexer = new QsciLexerSQL(m_editor);

    // ---- научные / инженерные языки ----
    else if (ext == "m")
        lexer = new QsciLexerMatlab(m_editor);
    else if (ext == "f90" || ext == "f95" || ext == "f03" || ext == "f08")
        lexer = new QsciLexerFortran(m_editor);
    else if (ext == "f" || ext == "for" || ext == "f77")
        lexer = new QsciLexerFortran77(m_editor);
    else if (ext == "pas" || ext == "pp" || ext == "dpr")
        lexer = new QsciLexerPascal(m_editor);
    else if (ext == "d")
        lexer = new QsciLexerD(m_editor);
    else if (ext == "idl")
        lexer = new QsciLexerIDL(m_editor);
    else if (ext == "v" || ext == "vh" || ext == "sv" || ext == "svh")
        lexer = new QsciLexerVerilog(m_editor);
    else if (ext == "vhd" || ext == "vhdl")
        lexer = new QsciLexerVHDL(m_editor);
    else if (ext == "asm" || ext == "s")
        lexer = new QsciLexerNASM(m_editor); // конкретный диалект (NASM); QsciLexerAsm — абстрактный базовый класс
    else if (ext == "cir" || ext == "sp" || ext == "spice")
        lexer = new QsciLexerSpice(m_editor);
    else if (ext == "pov")
        lexer = new QsciLexerPOV(m_editor);
    else if (ext == "ps" || ext == "eps")
        lexer = new QsciLexerPostScript(m_editor);
    else if (ext == "tex" || ext == "sty" || ext == "cls" || ext == "ltx")
        lexer = new QsciLexerTeX(m_editor);
    else if (ext == "avs" || ext == "avsi")
        lexer = new QsciLexerAVS(m_editor);
    else if (ext == "edi")
        lexer = new QsciLexerEDIFACT(m_editor);

    // ---- hex-форматы прошивок ----
    else if (ext == "hex")
        lexer = new QsciLexerIntelHex(m_editor);
    else if (ext == "srec" || ext == "s19" || ext == "s28" || ext == "s37")
        lexer = new QsciLexerSRec(m_editor);
    else if (ext == "tek")
        lexer = new QsciLexerTekHex(m_editor);

    styleLexer(lexer); // красим новый лексер в текущую тему сразу, до показа
    m_editor->setLexer(lexer);
}

void TextEditorView::applyTheme(const Theme &t)
{
    m_theme = t;

    m_editor->setColor(t.editorForeground);
    m_editor->setPaper(t.editorBackground);
    m_editor->setCaretLineBackgroundColor(t.caretLineBackground);
    m_editor->setCaretForegroundColor(t.caretForeground);
    m_editor->setMarginsBackgroundColor(t.marginBackground);
    m_editor->setMarginsForegroundColor(t.marginForeground);
    m_editor->setSelectionBackgroundColor(t.editorSelectionBackground);
    m_editor->setSelectionForegroundColor(t.editorSelectionForeground);

    styleLexer(m_editor->lexer());
}

void TextEditorView::styleLexer(QsciLexer *lexer)
{
    if (!lexer)
        return;

    const Theme &t = m_theme;
    // Моноширинный шрифт для всех стилей: у многих лексеров QScintilla по умолчанию пропорциональный
    const QFont font = editorFont();
    lexer->setDefaultFont(font);
    lexer->setFont(font);
    lexer->setDefaultPaper(t.editorBackground);
    lexer->setDefaultColor(t.editorForeground);
    lexer->setPaper(t.editorBackground);
    lexer->setColor(t.editorForeground);

    // Проходим по всем стилям, которые определяет конкретный лексер (номера
    // стилей у каждого лексера свои, но у каждого стиля есть человекочитаемое
    // description() вроде "Comment", "Double-quoted string", "Keyword" —
    // красим по совпадению ключевых слов в описании, это работает одинаково
    // для всех ~40 лексеров без привязки к конкретным константам каждого.
    for (int i = 0; i < 128; ++i) {
        QString desc = lexer->description(i);
        if (desc.isEmpty())
            continue;

        lexer->setPaper(t.editorBackground, i); // фон — всегда фон редактора, без исключений

        QString d = desc.toLower();
        if (d.contains("comment"))
            lexer->setColor(t.syntaxComment, i);
        else if (d.contains("string") || d.contains("character"))
            lexer->setColor(t.syntaxString, i);
        else if (d.contains("number"))
            lexer->setColor(t.syntaxNumber, i);
        else if (d.contains("keyword"))
            lexer->setColor(t.syntaxKeyword, i);
        else if (d.contains("preprocessor"))
            lexer->setColor(t.syntaxPreprocessor, i);
        else if (d.contains("class") || d.contains("type") || d.contains("identifier"))
            lexer->setColor(t.syntaxClassName, i);
        else if (d.contains("operator"))
            lexer->setColor(t.syntaxOperator, i);
        else
            lexer->setColor(t.editorForeground, i);
    }
}

QString TextEditorView::statusSummary() const
{
    int len = m_editor->length();
    int lines = m_editor->lines();
    QString s = tr("Length: %1  Lines: %2%3").arg(len).arg(lines).arg(m_dirty ? "  *" : "");
    if (!m_editor->lexer() && len > kLargeFileThreshold)
        s += tr("  (highlighting off — large file)");
    return s;
}

QString TextEditorView::cursorSummary() const
{
    int line = 0, col = 0;
    m_editor->getCursorPosition(&line, &col);
    int pos = m_editor->positionFromLineIndex(line, col);
    return tr("Ln: %1  Col: %2  Pos: %3").arg(line + 1).arg(col + 1).arg(pos);
}

QString TextEditorView::eolSummary() const
{
    return QStringLiteral("%1 / %2").arg(TextCodec::shortLabel(m_encoding), eolModeLabel(m_editor->eolMode()));
}

void TextEditorView::showEolMenu()
{
    QMenu menu(this);
    auto *group = new QActionGroup(&menu);
    group->setExclusive(true);

    struct { QsciScintilla::EolMode mode; const char *label; } options[] = {
        { QsciScintilla::EolWindows, "Windows (CR LF)" },
        { QsciScintilla::EolUnix,    "Unix (LF)" },
        { QsciScintilla::EolMac,     "Macintosh (CR)" },
    };

    QsciScintilla::EolMode current = m_editor->eolMode();

    for (const auto &opt : options) {
        QAction *act = menu.addAction(tr(opt.label));
        act->setCheckable(true);
        act->setChecked(opt.mode == current);
        act->setData(int(opt.mode));
        group->addAction(act);
    }
    menu.addSeparator();
    QMenu *reopen = menu.addMenu(tr("Reopen with Encoding"));
    QMenu *convert = menu.addMenu(tr("Convert to Encoding"));
    for (const TextCodec::Info &e : TextCodec::all()) {
        QAction *r = reopen->addAction(e.label);
        r->setCheckable(true);
        r->setChecked(e.id == m_encoding);
        connect(r, &QAction::triggered, this, [this, id = e.id] { reopenWithEncoding(id); });
        QAction *c = convert->addAction(e.label);
        c->setCheckable(true);
        c->setChecked(e.id == m_encoding);
        connect(c, &QAction::triggered, this, [this, id = e.id] { convertToEncoding(id); });
    }

    QAction *chosen = menu.exec(QCursor::pos());
    if (!chosen || !group->actions().contains(chosen))
        return;

    auto newMode = static_cast<QsciScintilla::EolMode>(chosen->data().toInt());
    if (newMode == current)
        return;

    // Конвертируем существующий текст в новый стиль (как в Notepad++ при
    // выборе пункта из этого же меню), а не только выставляем режим для
    // будущего ввода.
    m_editor->convertEols(newMode);
    m_editor->setEolMode(newMode);
    m_dirty = true; // конвертация реально меняет байты файла
    emit dirtyChanged(true);
    emit statusChanged();
}

QString TextEditorView::selectedText() const
{
    return m_editor->selectedText();
}

void TextEditorView::goToLine(int line)
{
    if (line < 1)
        return;
    m_editor->setCursorPosition(line - 1, 0);
    m_editor->ensureLineVisible(line - 1);
    m_editor->setFocus();
}

int TextEditorView::currentLine() const
{
    int line = 0, col = 0;
    m_editor->getCursorPosition(&line, &col);
    return line + 1;
}

int TextEditorView::lineCount() const
{
    return m_editor->lines();
}

void TextEditorView::showFind(bool replace)
{
    m_findBar->open(replace);
}

void TextEditorView::findNext(bool backwards)
{
    m_findBar->findNext(backwards);
}

// ---------------------------------------------------------------- кодировка

bool TextEditorView::reopenWithEncoding(const QString &id)
{
    if (m_localTempPath.isEmpty() || id == m_encoding)
        return false;
    if (m_dirty && QMessageBox::question(this, tr("Reopen with Encoding"),
                                         tr("Unsaved changes will be lost. Reopen \u201c%1\u201d in %2?")
                                             .arg(QFileInfo(m_path).fileName(), TextCodec::label(id))) != QMessageBox::Yes)
        return false;
    int line = 0, col = 0;
    m_editor->getCursorPosition(&line, &col);
    // Копия файла (или сам файл для локальной папки) — ровно те байты, что на сервере
    loadTextIntoEditor(m_localTempPath, id);
    m_editor->setCursorPosition(qMin(line, m_editor->lines() - 1), 0);
    m_dirty = false;
    emit dirtyChanged(false);
    emit statusChanged();
    return true;
}

void TextEditorView::convertToEncoding(const QString &id)
{
    if (id == m_encoding)
        return;
    m_encoding = id;
    m_dirty = true; // при сохранении файл будет записан в новой кодировке
    emit dirtyChanged(true);
    emit statusChanged();
}

void TextEditorView::showEncodingMenu(const QPoint &globalPos)
{
    Q_UNUSED(globalPos)
    showEolMenu();
}

// ---------------------------------------------------------------- шрифт и масштаб

QFont TextEditorView::editorFont()
{
    QFont f;
    const QString saved = QSettings().value(QStringLiteral("editor/font")).toString();
    if (!saved.isEmpty() && f.fromString(saved))
        return f;
    f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const QStringList fams = QFontDatabase::families();
    for (const char *name : {"Cascadia Mono", "Consolas", "JetBrains Mono", "SF Mono", "Menlo", "DejaVu Sans Mono",
                             "Liberation Mono", "Ubuntu Mono"}) {
        if (fams.contains(QString::fromLatin1(name))) {
            f.setFamily(QString::fromLatin1(name));
            break;
        }
    }
    f.setStyleHint(QFont::Monospace);
    f.setFixedPitch(true);
    f.setPointSize(10);
    return f;
}

void TextEditorView::setEditorFont(const QFont &f)
{
    QSettings().setValue(QStringLiteral("editor/font"), f.toString());
}

int TextEditorView::zoom()
{
    return QSettings().value(QStringLiteral("editor/zoom"), 0).toInt();
}

void TextEditorView::setZoom(int level)
{
    QSettings().setValue(QStringLiteral("editor/zoom"), qBound(-8, level, 20));
}

void TextEditorView::applyEditorSettings()
{
    const QFont f = editorFont();
    m_editor->setFont(f);
    m_editor->setMarginsFont(f);
    styleLexer(m_editor->lexer());
    m_editor->zoomTo(zoom());
    m_editor->setMarginWidth(0, QStringLiteral("00000"));
    // Доступность: толще и не мигающий курсор — его легче найти глазами
    m_editor->setCaretWidth(UiZoom::caretWidth());
    m_editor->SendScintilla(QsciScintillaBase::SCI_SETCARETPERIOD, UiZoom::caretBlink() ? 500 : 0);
}

// ---------------------------------------------------------------------
// Изменения файла снаружи
// ---------------------------------------------------------------------

void TextEditorView::showExternalChange(ExternalChange kind)
{
    qDeleteAll(m_changeButtons);
    m_changeButtons.clear();
    auto *lay = static_cast<QHBoxLayout *>(m_changeBar->layout());
    auto add = [this, lay](const QString &text, void (TextEditorView::*sig)()) {
        auto *b = new QPushButton(text, m_changeBar);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, sig);
        lay->addWidget(b);
        m_changeButtons << b;
    };
    if (kind == ExternalChange::Modified) {
        m_changeLabel->setText(m_dirty
            ? tr("<b>This file was changed on the server</b> while you were editing it.")
            : tr("<b>This file was changed on the server.</b>"));
        add(tr("Reload"), &TextEditorView::externalReloadRequested);
        add(tr("Compare\u2026"), &TextEditorView::externalCompareRequested);
        add(tr("Keep Mine"), &TextEditorView::externalKeepRequested);
    } else {
        m_changeLabel->setText(tr("<b>This file was deleted or renamed on the server.</b>"));
        add(tr("Save to Recreate"), &TextEditorView::externalSaveRequested);
        add(tr("Close Tab"), &TextEditorView::externalCloseRequested);
        add(tr("Dismiss"), &TextEditorView::externalKeepRequested);
    }
    m_changeBar->show();
}

void TextEditorView::hideExternalChange()
{
    m_changeBar->hide();
}

QString TextEditorView::editorText() const
{
    return m_editor->text();
}

bool TextEditorView::reloadFromBackend(FileBackend *backend)
{
    int line = 0, index = 0;
    m_editor->getCursorPosition(&line, &index);
    const int firstVisible = m_editor->firstVisibleLine();
    const QString encoding = m_encoding;
    if (!loadFromBackend(backend, m_path, -1))
        return false;
    if (encoding != m_encoding) // кодировку выбирали вручную — сохраняем выбор
        reopenWithEncoding(encoding);
    m_editor->setFirstVisibleLine(qMin(firstVisible, qMax(0, m_editor->lines() - 1)));
    m_editor->setCursorPosition(qMin(line, qMax(0, m_editor->lines() - 1)), index);
    hideExternalChange();
    return true;
}
