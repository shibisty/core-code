#include "mainwindow.h"

#include "connectionmanager.h"
#include "connectionprofile.h"
#include "backendregistry.h"
#include "localbackend.h"
#include "thememanager.h"
#include "languages.h"

#include "filetreepanel.h"
#include "documentview.h"
#include "viewerregistry.h"
#include "texteditorview.h"
#include "hexview.h"
#include "pane.h"
#include "workspace.h"
#include "workspacedock.h"
#include "chatpanel.h"
#include "bottompanel.h"
#include "backendworker.h"
#include "toolregistry.h"
#include "findinfilesview.h"
#include "textdiff.h"
#include "diffdialog.h"
#include "backendproxy.h"
#include "sidepanel.h"
#include "tour.h"
#include "connectionindicator.h"
#include "connecttask.h"
#include "accessibilitydialog.h"
#include "uizoom.h"
#include "textcodec.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCloseEvent>
#include <QComboBox>
#include <QHBoxLayout>
#include <QStyleHints>
#include <QGuiApplication>
#include <QWheelEvent>
#include <QSignalBlocker>
#include <QClipboard>
#include <QLibraryInfo>
#include <QTemporaryDir>
#include <QPushButton>
#include <algorithm>
#include <functional>
#include <QDirIterator>
#include <QFontDialog>
#include <QStandardPaths>
#include "aitools.h"
#include "mcpclient.h"
#include "mcpserver.h"
#include <QDesktopServices>
#include <QUrl>

#include <QApplication>
#include <QTranslator>
#include <QSettings>
#include <QMenuBar>
#include <QToolBar>
#include <QToolButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QSplitter>
#include <QLabel>
#include <QMessageBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QListWidget>
#include <QWidgetAction>
#include <QFrame>
#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QEvent>
#include <QEventLoop>
#include <QPointer>
#include <QProgressDialog>
#include <QThread>
#include <QTimer>
#include <climits>

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    QSettings settings;
    // ConnectionProfile по умолчанию имеет тип "ssh"; пустой тип = «подключения нет»
    m_currentProfile.type.clear();

    // Переводчик нужно поставить ДО построения меню/UI — иначе первые tr()
    // вызовы возьмут английский текст и он "запечётся" в уже созданных
    // QAction/QLabel до следующего вызова retranslateUi().
    installTranslatorForLanguage(settings.value("ui/language", "en").toString());

    buildUi();
    buildActions();
    setConnectedState(false);

    // Тема: раньше хранилась флагом ui/darkTheme — переносим в ui/theme
    if (!settings.contains("ui/theme"))
        settings.setValue("ui/theme", settings.contains("ui/darkTheme")
                                          ? (settings.value("ui/darkTheme").toBool() ? "dark" : "light")
                                          : "system");
    UiZoom::rememberSystemFont(QApplication::font());
    applyAppearanceSettings();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (m_themeId == QLatin1String("system"))
            applyTheme(m_themeId); // система сменила светлую/тёмную схему
    });
#endif
    qApp->installEventFilter(this); // Ctrl + колесо мыши — масштаб области под курсором

    m_keepAliveTimer = new QTimer(this);
    m_keepAliveTimer->setInterval(30000);
    connect(m_keepAliveTimer, &QTimer::timeout, this, &MainWindow::onKeepAlive);
    m_keepAliveTimer->start();

    // Открытые файлы могли изменить на сервере (git pull, коллега, скрипт, Claude Code через MCP):
    // вкладки на виду проверяем раз в 5 с, все — когда окно снова становится активным
    m_changeTimer = new QTimer(this);
    m_changeTimer->setInterval(5000);
    connect(m_changeTimer, &QTimer::timeout, this, &MainWindow::checkVisibleViews);
    m_changeTimer->start();
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState st) {
        if (st == Qt::ApplicationActive)
            checkAllViews();
    });

    BackendProxy::setDialogParent(this); // окно «Reading folder… [Cancel]» для долгих операций
    AiTools::setHost(this); // инструменты чата видят этот редактор
    McpManager::instance()->reload(); // MCP-серверы для чата запускаются в фоне
    if (McpServer::enabled())
        McpServer::instance()->start(); // наш MCP-сервер для Claude Code, Cursor…

    resize(1200, 750);
    if (!settings.value("ui/geometry").toByteArray().isEmpty())
        restoreGeometry(settings.value("ui/geometry").toByteArray());
    updateWindowTitle();
}

MainWindow::~MainWindow()
{
    saveSession(); // closeEvent мог не прийти (выход из приложения иначе, чем закрытием окна)
    QSettings s;
    if (!m_rightPanel->isHidden())
        s.setValue("ui/mainSplitter", m_splitter->saveState()); // скрытая панель дала бы нулевую ширину
    s.setValue("ui/chatVisible", !m_rightPanel->isHidden());
    AiTools::setHost(nullptr);
    delete m_toolWorker;
    delete m_backend;
}

// ---------------------------------------------------------------------
// Построение UI
// ---------------------------------------------------------------------

void MainWindow::buildUi()
{
    m_treePanel = new FileTreePanel(this);
    connect(m_treePanel, &FileTreePanel::fileActivated, this, &MainWindow::onFileActivated);
    connect(m_treePanel, &FileTreePanel::contextMenuRequestedFor, this, &MainWindow::onTreeContextMenu);
    connect(m_treePanel, &FileTreePanel::renameRequested, this, &MainWindow::renameSelected);
    connect(m_treePanel, &FileTreePanel::deleteRequested, this, &MainWindow::onDeleteSelected);
    connect(m_treePanel, &FileTreePanel::moveRequested, this, &MainWindow::moveItem, Qt::QueuedConnection);
    connect(m_treePanel, &FileTreePanel::filesDropped, this, &MainWindow::uploadLocal, Qt::QueuedConnection);
    // Очередью: переподключение заменит модель дерева, а сигнал приходит из её же кода
    connect(m_treePanel, &FileTreePanel::backendDisconnected, this, &MainWindow::onTreeBackendDisconnected,
            Qt::QueuedConnection);

    // Центр: стопка рабочих областей — в каждой до четырёх панелей со вкладками.
    m_stack = new QStackedWidget(this);

    // Центр по вертикали: рабочие области сверху, нижняя панель инструментов снизу
    m_bottom = new BottomPanel(this);
    m_bottom->hide();
    connect(m_bottom, &BottomPanel::emptied, this, [this] { setBottomVisible(false); });
    m_centerSplit = new QSplitter(Qt::Vertical, this);
    m_centerSplit->addWidget(m_stack);
    m_centerSplit->addWidget(m_bottom);
    m_centerSplit->setStretchFactor(0, 1);
    m_centerSplit->setStretchFactor(1, 0);
    m_centerSplit->setHandleWidth(4);
    m_centerSplit->setChildrenCollapsible(false);

    // Правая панель с вкладками: Claude (чат) и Git (создаётся при первом открытии)
    m_rightPanel = new SidePanel(this);
    m_chatPanel = new ChatPanel(m_rightPanel);
    connect(m_chatPanel, &ChatPanel::openPathRequested, this, &MainWindow::openPathFromChat);
    m_rightPanel->addPage(QStringLiteral("chat"), QStringLiteral("Claude"), m_chatPanel);
    for (const ToolInfo &ti : ToolRegistry::instance().all()) {
        if (ti.placement != ToolInfo::Side)
            continue;
        m_rightPanel->addLazyPage(ti.id, QCoreApplication::translate("Tools", ti.titleKey), [this, id = ti.id]() -> QWidget * {
            const ToolInfo *info = ToolRegistry::instance().find(id);
            ToolView *view = info ? info->create(this, m_rightPanel) : nullptr;
            if (!view)
                return nullptr;
            view->applyTheme(m_currentTheme);
            connect(view, &DocumentView::statusChanged, this, &MainWindow::updateStatusBar);
            QTimer::singleShot(0, this, [this] { applyAreaZoom(UiZoom::Chat); });
            return view;
        });
    }
    connect(m_rightPanel, &SidePanel::currentChanged, this, [](const QString &id) {
        QSettings().setValue("ui/rightTab", id);
    });

    m_splitter = new QSplitter(this);
    m_splitter->addWidget(m_treePanel);
    m_splitter->addWidget(m_centerSplit);
    m_splitter->addWidget(m_rightPanel);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setHandleWidth(4);            // явные вертикальные разделители
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setSizes({260, 700, 320});
    {
        QSettings st;
        const QByteArray saved = st.value("ui/mainSplitter").toByteArray();
        if (!saved.isEmpty())
            m_splitter->restoreState(saved);
        m_rightPanel->setVisible(st.value("ui/chatVisible", true).toBool());
        const QString tab = st.value("ui/rightTab", "chat").toString();
        if (tab != QLatin1String("chat")) // Git и др. — после построения окна (нужна тема, подключение)
            QTimer::singleShot(0, this, [this, tab] { m_rightPanel->setCurrent(tab); });
    }

    // Переключатель рабочих областей внизу окна — как в Explorer
    m_dock = new WorkspaceDock(this);
    connect(m_dock, &WorkspaceDock::activated, this, &MainWindow::switchToWorkspace);
    connect(m_dock, &WorkspaceDock::addRequested, this, [this] { newWorkspace(); });
    connect(m_dock, &WorkspaceDock::renameRequested, this, &MainWindow::renameWorkspace);
    connect(m_dock, &WorkspaceDock::closeRequested, this, &MainWindow::closeWorkspace);
    connect(m_dock, &WorkspaceDock::colorChosen, this, [this](Workspace *ws, const QColor &c) {
        ws->color = c;
        refreshDock();
    });

    auto *central = new QWidget(this);
    auto *centralLay = new QVBoxLayout(central);
    centralLay->setContentsMargins(0, 0, 0, 0);
    centralLay->setSpacing(0);
    centralLay->addWidget(m_splitter, 1);
    centralLay->addWidget(m_dock);
    setCentralWidget(central);

    m_statusLenLines = new QLabel(tr("length / lines"), this);
    m_statusLnCol = new QLabel(tr("Ln / Col / Pos"), this);
    m_statusCharsetEol = new QLabel("UTF-8 / LF", this);
    m_statusCharsetEol->setCursor(Qt::PointingHandCursor);
    m_statusCharsetEol->setToolTip(tr("Click to change line ending style"));
    m_statusCharsetEol->installEventFilter(this);
    // Состояние подключения — первым слева, как в VS Code
    m_connIndicator = new ConnectionIndicator(this);
    connect(m_connIndicator, &ConnectionIndicator::clicked, this, &MainWindow::showConnectionMenu);
    statusBar()->addWidget(m_connIndicator);
    // Короткие сообщения («Saved», «reloaded») — рядом с индикатором, не вместо него:
    // QStatusBar::showMessage() прятал бы индикатор подключения
    m_flashLabel = new QLabel(this);
    m_flashLabel->setContentsMargins(8, 0, 8, 0);
    m_flashLabel->hide();
    statusBar()->addWidget(m_flashLabel);
    m_flashTimer = new QTimer(this);
    m_flashTimer->setSingleShot(true);
    connect(m_flashTimer, &QTimer::timeout, m_flashLabel, &QLabel::hide);
    statusBar()->addWidget(m_statusLenLines, 1);
    statusBar()->addWidget(m_statusLnCol, 1);
    statusBar()->addPermanentWidget(m_statusCharsetEol);

    // Переключатель темы — иконкой в правом углу строки меню, а не пунктом
    // меню/тулбара. Создаётся один раз (buildUi вызывается только в
    // конструкторе) и переживает retranslateUi(), т.к. corner widget не
    // трогается menuBar()->clear().
    auto *corner = new QWidget(this);
    auto *cornerLay = new QHBoxLayout(corner);
    cornerLay->setContentsMargins(0, 0, 6, 0);
    cornerLay->setSpacing(4);
    m_themeCombo = new QComboBox(corner);
    m_themeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_themeCombo->setFocusPolicy(Qt::TabFocus);
    connect(m_themeCombo, &QComboBox::activated, this, &MainWindow::onThemeSelected);
    m_a11yButton = new QToolButton(corner);
    m_a11yButton->setText(QStringLiteral("Aa"));
    m_a11yButton->setAutoRaise(true);
    m_a11yButton->setCursor(Qt::PointingHandCursor);
    connect(m_a11yButton, &QToolButton::clicked, this, [this] { showAccessibilityDialog(false); });
    cornerLay->addWidget(m_themeCombo);
    cornerLay->addWidget(m_a11yButton);
    menuBar()->setCornerWidget(corner, Qt::TopRightCorner);

    // Первая рабочая область — после статус-бара: её создание обновляет статус
    newWorkspace();
    connect(qApp, &QApplication::focusChanged, this, &MainWindow::onFocusChanged);
}

void MainWindow::buildActions()
{
    auto *fileMenu = menuBar()->addMenu(tr("File"));
    m_actConnect = fileMenu->addAction(tr("Connections..."), this, &MainWindow::onConnect);
    m_actDisconnect = fileMenu->addAction(tr("Disconnect"), this, &MainWindow::onDisconnect);
    fileMenu->addSeparator();
    m_actSave = fileMenu->addAction(tr("Save"), this, &MainWindow::onSave);
    m_actSave->setShortcut(QKeySequence::Save);
    m_actSaveAs = fileMenu->addAction(tr("Save As..."), this, &MainWindow::onSaveAs);
    QAction *actSaveAll = fileMenu->addAction(tr("Save All"), this, [this] { saveAll(); });
    actSaveAll->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+S")));
    fileMenu->addSeparator();
    QAction *actRestore = fileMenu->addAction(tr("Restore Session on Startup"));
    actRestore->setCheckable(true);
    actRestore->setChecked(QSettings().value(QStringLiteral("session/restore"), true).toBool());
    connect(actRestore, &QAction::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("session/restore"), on); });
    QAction *actAutoReload = fileMenu->addAction(tr("Reload Unedited Files Changed on Server"));
    actAutoReload->setCheckable(true);
    actAutoReload->setChecked(QSettings().value(QStringLiteral("editor/autoReload"), true).toBool());
    actAutoReload->setToolTip(tr("Tabs without unsaved changes reload by themselves; tabs with changes show a notice"));
    connect(actAutoReload, &QAction::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("editor/autoReload"), on); });
    fileMenu->addSeparator();

    auto *importMenu = fileMenu->addMenu(tr("Import"));
    importMenu->addAction(tr("Import from FileZilla..."), this, &MainWindow::onImportFileZilla);
    importMenu->addAction(tr("Import from PuTTY"), this, &MainWindow::onImportPutty);

    auto *exportMenu = fileMenu->addMenu(tr("Export"));
    exportMenu->addAction(tr("Export to FileZilla..."), this, &MainWindow::onExportFileZilla);
    exportMenu->addAction(tr("Export to PuTTY"), this, &MainWindow::onExportPutty);
    fileMenu->addSeparator();
    QAction *actExit = fileMenu->addAction(tr("Exit"), this, &QWidget::close);
    actExit->setShortcut(QKeySequence(QStringLiteral("Ctrl+Q")));

    auto *editMenu = menuBar()->addMenu(tr("Edit"));
    m_actNewFile = editMenu->addAction(tr("New File"), this, &MainWindow::onNewFile);
    m_actNewFolder = editMenu->addAction(tr("New Folder"), this, &MainWindow::onNewFolder);
    m_actDelete = editMenu->addAction(tr("Delete"), this, &MainWindow::onDeleteSelected);
    editMenu->addSeparator();
    m_actRefresh = editMenu->addAction(tr("Refresh Tree"), this, &MainWindow::onRefresh);

    auto *searchMenu = menuBar()->addMenu(tr("Search"));
    auto addSearch = [this, searchMenu](const QString &text, const QString &keys, std::function<void(TextEditorView *)> fn) {
        QAction *a = searchMenu->addAction(text);
        a->setShortcut(QKeySequence(keys));
        connect(a, &QAction::triggered, this, [this, fn] {
            if (TextEditorView *v = currentTextView())
                fn(v);
        });
        return a;
    };
    addSearch(tr("Find…"), QStringLiteral("Ctrl+F"), [](TextEditorView *v) { v->showFind(false); });
    addSearch(tr("Replace…"), QStringLiteral("Ctrl+H"), [](TextEditorView *v) { v->showFind(true); });
    addSearch(tr("Find Next"), QStringLiteral("F3"), [](TextEditorView *v) { v->findNext(false); });
    addSearch(tr("Find Previous"), QStringLiteral("Shift+F3"), [](TextEditorView *v) { v->findNext(true); });
    searchMenu->addSeparator();
    QAction *actFiles = searchMenu->addAction(tr("Find in Files…"));
    actFiles->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
    connect(actFiles, &QAction::triggered, this, &MainWindow::findInFiles);
    QAction *actGoto = searchMenu->addAction(tr("Go to Line…"));
    actGoto->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    connect(actGoto, &QAction::triggered, this, &MainWindow::goToLine);
    auto *viewMenu = menuBar()->addMenu(tr("View"));
    // Масштаб — той области, где фокус (код, дерево, чат, нижняя панель)
    QAction *zin = viewMenu->addAction(tr("Zoom In"));
    zin->setShortcuts({QKeySequence(QStringLiteral("Ctrl+=")), QKeySequence(QStringLiteral("Ctrl++"))});
    connect(zin, &QAction::triggered, this, [this] { zoomArea(focusedArea(), 1); });
    QAction *zout = viewMenu->addAction(tr("Zoom Out"));
    zout->setShortcut(QKeySequence(QStringLiteral("Ctrl+-")));
    connect(zout, &QAction::triggered, this, [this] { zoomArea(focusedArea(), -1); });
    QAction *zreset = viewMenu->addAction(tr("Reset Zoom"));
    zreset->setShortcut(QKeySequence(QStringLiteral("Ctrl+0")));
    connect(zreset, &QAction::triggered, this, [this] { zoomArea(focusedArea(), 0); });
    viewMenu->addAction(tr("Reset Zoom Everywhere"), this, [this] {
        for (int a : {UiZoom::Tree, UiZoom::Chat, UiZoom::Bottom, UiZoom::Center})
            zoomArea(a, 0);
    });
    viewMenu->addAction(tr("Editor Font…"), this, &MainWindow::chooseEditorFont);
    viewMenu->addAction(tr("Accessibility && Appearance…"), this, [this] { showAccessibilityDialog(false); });
    viewMenu->addSeparator();
    m_actChat = viewMenu->addAction(tr("Right Panel"));
    m_actChat->setCheckable(true);
    m_actChat->setChecked(!m_rightPanel->isHidden());
    connect(m_actChat, &QAction::toggled, this, [this](bool on) {
        m_rightPanel->setVisible(on);
        QSettings().setValue("ui/chatVisible", on);
    });
    // Ctrl+Shift+L — к чату (открыть панель, вкладку Claude, поле ввода)
    QAction *actClaude = viewMenu->addAction(tr("Claude Chat"));
    actClaude->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")));
    connect(actClaude, &QAction::triggered, this, [this] {
        showRightPanel(QStringLiteral("chat"));
        m_chatPanel->focusInput();
    });
    m_actBottom = viewMenu->addAction(tr("Bottom Panel"));
    m_actBottom->setCheckable(true);
    m_actBottom->setChecked(m_bottom->isVisibleTo(this));
    m_actBottom->setShortcut(QKeySequence(QStringLiteral("Ctrl+J")));
    connect(m_actBottom, &QAction::toggled, this, [this](bool on) {
        if (on && m_bottom->count() == 0)
            openTool(QStringLiteral("command")); // пустая панель бессмысленна
        else
            setBottomVisible(on);
    });
    viewMenu->addSeparator();
    auto *actNewWs = viewMenu->addAction(tr("New Workspace"));
    actNewWs->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")));
    connect(actNewWs, &QAction::triggered, this, [this] { newWorkspace(); });
    auto *actCloseWs = viewMenu->addAction(tr("Close Workspace"));
    connect(actCloseWs, &QAction::triggered, this, [this] { closeWorkspace(m_ws); });
    auto *actPrevWs = viewMenu->addAction(tr("Previous Workspace"));
    actPrevWs->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+PgUp")));
    connect(actPrevWs, &QAction::triggered, this, [this] { switchWorkspaceBy(-1); });
    auto *actNextWs = viewMenu->addAction(tr("Next Workspace"));
    actNextWs->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+PgDown")));
    connect(actNextWs, &QAction::triggered, this, [this] { switchWorkspaceBy(1); });
    viewMenu->addSeparator();
    auto *actSplit = viewMenu->addAction(tr("Split Pane"));
    actSplit->setShortcut(QKeySequence(QStringLiteral("Ctrl+\\")));
    connect(actSplit, &QAction::triggered, this, [this] { if (m_ws) m_ws->addPane(); });
    auto *actClosePane = viewMenu->addAction(tr("Close Pane"));
    connect(actClosePane, &QAction::triggered, this, [this] {
        if (m_ws && m_ws->activePane())
            m_ws->closePane(m_ws->activePane());
    });
    auto *encMenu = menuBar()->addMenu(tr("Encoding"));
    connect(encMenu, &QMenu::aboutToShow, this, [this, encMenu] { fillEncodingMenu(encMenu); });

    auto *toolsMenu = menuBar()->addMenu(tr("Tools"));
    for (const ToolInfo &ti : ToolRegistry::instance().all()) {
        QAction *a = toolsMenu->addAction(ti.title());
        if (!ti.shortcut.isEmpty())
            a->setShortcut(QKeySequence(ti.shortcut));
        const QString id = ti.id;
        connect(a, &QAction::triggered, this, [this, id] { openTool(id); });
    }

    buildLanguageMenu(menuBar());

    auto *helpMenu = menuBar()->addMenu(tr("Help"));
    helpMenu->addAction(tr("Quick Tour"), this, &MainWindow::startTour);
    helpMenu->addAction(tr("Accessibility && Appearance…"), this, [this] { showAccessibilityDialog(false); });
    helpMenu->addSeparator();
    helpMenu->addAction(tr("About Core Code"), this, [this] {
        QMessageBox::about(this, tr("About Core Code"),
            tr("<h3>Core Code %1</h3><p>An editor for code on your servers: SSH/SFTP, FTP or a local folder, "
               "with Git, terminals and Claude.</p><p><a href=\"https://github.com/shibisty/core-code\">"
               "github.com/shibisty/core-code</a></p>").arg(QApplication::applicationVersion()));
    });

    auto *toolbar = addToolBar(tr("Main"));
    m_toolbar = toolbar; // при retranslateUi() старый нужно будет удалить перед пересозданием
    toolbar->addAction(m_actConnect);
    toolbar->addAction(m_actDisconnect);
    toolbar->addSeparator();
    toolbar->addAction(m_actSave);
    toolbar->addSeparator();
    toolbar->addAction(m_actNewFile);
    toolbar->addAction(m_actNewFolder);
    toolbar->addAction(m_actDelete);
    toolbar->addAction(m_actRefresh);

    updateThemeSelector(); // тексты зависит от языка — обновляем при каждой пересборке меню
}

void MainWindow::buildLanguageMenu(QMenuBar *menuBar)
{
    auto *languageMenu = menuBar->addMenu(tr("Language"));

    QSettings settings;
    QString currentCode = settings.value("ui/language", "en").toString();

    // QMenu с ~70 обычными QAction на некоторых стилях (Fusion) сам решает
    // разбить список на колонки, если он не помещается по высоте экрана —
    // список получается неудобным для сканирования. QListWidget внутри меню
    // скроллится как обычный список, без этого эффекта.
    auto *listWidget = new QListWidget(languageMenu);
    listWidget->setFrameShape(QFrame::NoFrame);
    listWidget->setMaximumHeight(500);
    listWidget->setMinimumWidth(260);

    QListWidgetItem *currentItem = nullptr;
    for (const auto &lang : interfaceLanguages()) {
        // Machine-drafted translations not yet checked by a native speaker
        const QString name = isReviewedLanguage(lang.second) ? lang.first
                                                              : lang.first + QStringLiteral(" (beta)");
        auto *item = new QListWidgetItem(name, listWidget);
        item->setData(Qt::UserRole, lang.second);
        if (lang.second == currentCode)
            currentItem = item;
    }
    if (currentItem) {
        listWidget->setCurrentItem(currentItem);
        listWidget->scrollToItem(currentItem, QAbstractItemView::PositionAtCenter);
    }

    auto *widgetAction = new QWidgetAction(languageMenu);
    widgetAction->setDefaultWidget(listWidget);
    languageMenu->addAction(widgetAction);

    connect(listWidget, &QListWidget::itemClicked, this, [this, languageMenu](QListWidgetItem *item) {
        QString code = item->data(Qt::UserRole).toString();
        languageMenu->close();
        setLanguage(code);
        const bool loaded = code == QLatin1String("en") || !m_translators.isEmpty();

        if (!loaded) {
            QMessageBox::information(this, tr("Language"),
                tr("No translation file found for \"%1\" yet (translations/ssheditor_%2.qm) — "
                   "staying in English.").arg(item->text(), code));
        }
    });
}

void MainWindow::setConnectedState(bool connected)
{
    updateConnIndicator();
    m_actDisconnect->setEnabled(connected);
    m_actNewFile->setEnabled(connected);
    m_actNewFolder->setEnabled(connected);
    m_actDelete->setEnabled(connected);
    m_actRefresh->setEnabled(connected);
    m_treePanel->setEnabled(connected);
}

bool MainWindow::ensureConnected()
{
    if (m_backend && m_backend->isConnected())
        return true;

    if (m_currentProfile.type.isEmpty())
        return false; // подключения вообще не было — реконнектить нечего

    // Операция ждёт соединения: переподключаемся (или ждём уже идущее) с окном прогресса
    if (!m_reconnecting)
        startReconnect();

    QProgressDialog progress(tr("The connection to \u201c%1\u201d was lost. Reconnecting\u2026").arg(m_connectionDisplayName),
                             tr("Cancel"), 0, 0, this);
    progress.setWindowTitle(tr("Reconnecting"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(400);
    const QString baseLabel = progress.labelText();
    connect(this, &MainWindow::connectStage, &progress, [&progress, baseLabel](const QString &t) {
        progress.setLabelText(baseLabel + QStringLiteral("\n") + t);
    });
    bool ok = false;
    QEventLoop loop;
    connect(this, &MainWindow::reconnectFinished, &loop, [&](bool r) { ok = r; loop.quit(); });
    connect(&progress, &QProgressDialog::canceled, &loop, [&] { cancelReconnect(); loop.quit(); });
    loop.exec();
    progress.reset();

    if (ok)
        return true;
    if (!progress.wasCanceled() && !m_reconnectError.isEmpty()) {
        QMessageBox box(QMessageBox::Warning, tr("Reconnect Failed"),
                        tr("Cannot reconnect to \u201c%1\u201d:\n%2").arg(m_connectionDisplayName, m_reconnectError),
                        QMessageBox::Retry | QMessageBox::Cancel, this);
        if (box.exec() == QMessageBox::Retry)
            return ensureConnected();
    }
    return false;
}

bool MainWindow::withReconnect(const std::function<bool()> &op)
{
    if (!ensureConnected())
        return false;
    if (op())
        return true;
    if (userCancelled()) {
        // Cancel закрыл соединение посреди операции — повторять не надо,
        // а соединение восстановим в фоне к следующему действию
        if (m_backend && !m_backend->isConnected())
            startReconnect();
        return false;
    }
    if (m_backend && m_backend->isConnected())
        return false; // обычная ошибка (нет файла, нет прав…) — её уже показали
    if (!ensureConnected())
        return false;
    return op(); // один повтор после переподключения
}

void MainWindow::startReconnect()
{
    if (m_reconnecting || m_currentProfile.type.isEmpty())
        return;
    m_reconnectTry = 0;
    m_reconnectError.clear();
    reconnectAttempt();
}

void MainWindow::reconnectAttempt()
{
    static const int kMaxTries = 5;
    m_reconnecting = true;
    ++m_reconnectTry;
    const int gen = ++m_reconnectGen;
    m_connIndicator->setState(ConnectionIndicator::Reconnecting,
                              m_reconnectTry > 1 ? tr("Reconnecting to %1 (attempt %2 of %3)").arg(m_connectionDisplayName).arg(m_reconnectTry).arg(kMaxTries)
                                                 : tr("Connecting to %1").arg(m_connectionDisplayName),
                              tr("Starting\u2026"));

    // Любой тип — в фоновом потоке: окно не замирает на медленном или недоступном хосте
    if (m_reconnectTask) {
        m_reconnectTask->cancel();
        m_reconnectTask->deleteLater();
    }
    m_reconnectTask = new ConnectTask(m_currentProfile, this);
    connect(m_reconnectTask, &ConnectTask::stage, this, [this](const QString &text) {
        m_connIndicator->setDetail(text);
        emit connectStage(text);
    });
    ConnectTask *task = m_reconnectTask;
    connect(task, &ConnectTask::finished, this, [this, task, gen](FileBackend *b, const QString &err) {
        task->deleteLater();
        if (m_reconnectTask == task)
            m_reconnectTask = nullptr;
        onReconnectResult(gen, b, err);
    });
    task->start();
}

void MainWindow::onReconnectResult(int generation, FileBackend *backend, const QString &error)
{
    static const int kDelaysMs[] = {1000, 3000, 6000, 12000};
    static const int kMaxTries = 5;
    if (generation != m_reconnectGen) { // отменено или сменилось подключение
        delete backend;
        return;
    }
    if (backend) {
        FileBackend *old = m_backend;
        m_backend = new BackendProxy(backend); // вызовы — в своём потоке, окно не замирает
        delete old; // мёртвое соединение: прощаться с сервером не пытается
        m_reconnecting = false;
        m_reconnectTry = 0;
        m_reconnectError.clear();
        restoreToolConnection();
        const QStringList open = m_treePanel->expandedPaths();
        m_treePanel->setBackend(m_backend, m_remoteRoot);
        m_treePanel->expandPaths(open.isEmpty() ? QStringList{m_remoteRoot} : open); // как было до обрыва
        setConnectedState(true);
        updateWindowTitle();
        flashStatus(tr("Reconnected to %1").arg(m_connectionDisplayName), 4000);
        emit reconnectFinished(true);
        return;
    }
    m_reconnectError = error;
    if (m_reconnectTry < kMaxTries) {
        const int delay = kDelaysMs[qMin(m_reconnectTry - 1, 3)];
        m_connIndicator->setState(ConnectionIndicator::Reconnecting,
                                  tr("Reconnecting to %1 (attempt %2 of %3)").arg(m_connectionDisplayName).arg(m_reconnectTry).arg(kMaxTries),
                                  error);
        m_connIndicator->setRetryIn(delay);
        emit connectStage(tr("%1 \u2014 next attempt in %2 s").arg(error).arg(delay / 1000));
        const int gen = m_reconnectGen;
        QTimer::singleShot(delay, this, [this, gen] {
            if (gen == m_reconnectGen && m_reconnecting)
                reconnectAttempt();
        });
        return;
    }
    m_reconnecting = false;
    setConnectedState(false);
    updateConnIndicator(error);
    emit reconnectFinished(false);
}

void MainWindow::cancelReconnect()
{
    ++m_reconnectGen; // ответы идущих попыток будут проигнорированы
    if (m_reconnectTask) {
        m_reconnectTask->cancel();
        m_reconnectTask->deleteLater();
        m_reconnectTask = nullptr;
    }
    if (m_reconnecting) {
        m_reconnecting = false;
        updateConnIndicator(m_reconnectError.isEmpty() ? tr("cancelled") : m_reconnectError);
        emit reconnectFinished(false);
    }
}

QString MainWindow::connectionAddress() const
{
    const ConnectionProfile &p = m_currentProfile;
    if (p.type == QLatin1String("local"))
        return QDir::toNativeSeparators(m_remoteRoot);
    QString addr = p.host;
    if (!p.user.isEmpty())
        addr = p.user + QLatin1Char('@') + addr;
    if (p.port > 0 && !((p.type == QLatin1String("ssh") && p.port == 22) || (p.type == QLatin1String("ftp") && p.port == 21)))
        addr += QLatin1Char(':') + QString::number(p.port);
    return addr;
}

void MainWindow::updateConnIndicator(const QString &detail)
{
    if (!m_connIndicator)
        return;
    const BackendTypeInfo *info = BackendRegistry::instance().find(m_currentProfile.type);
    const QString type = info ? info->title() : m_currentProfile.type;
    if (m_reconnecting) {
        m_connIndicator->setDetail(detail);
    } else if (m_backend && m_backend->isConnected()) {
        m_connIndicator->setState(ConnectionIndicator::Connected,
                                  QStringLiteral("%1 \u00B7 %2").arg(m_connectionDisplayName, type), connectionAddress());
    } else if (!m_currentProfile.type.isEmpty()) {
        m_connIndicator->setState(ConnectionIndicator::Lost, tr("Connection to %1 lost").arg(m_connectionDisplayName),
                                  detail.isEmpty() ? tr("click to reconnect") : detail + tr(" \u2014 click to reconnect"));
    } else {
        m_connIndicator->setState(ConnectionIndicator::Disconnected, tr("Not connected"), tr("click to connect"));
    }
}

void MainWindow::showConnectionMenu(const QPoint &globalPos)
{
    QMenu menu(this);
    const bool connected = m_backend && m_backend->isConnected();
    if (m_reconnecting) {
        menu.addAction(tr("Stop Connecting"), this, [this] { cancelReconnect(); });
    } else if (connected) {
        menu.addAction(tr("Reconnect"), this, [this] {
            if (m_backend)
                m_backend->disconnectBackend(); // принудительно: новое соединение тем же профилем
            startReconnect();
        });
        menu.addAction(tr("Disconnect"), this, &MainWindow::onDisconnect);
    } else if (!m_currentProfile.type.isEmpty()) {
        menu.addAction(tr("Reconnect Now"), this, [this] { startReconnect(); });
        menu.addAction(tr("Disconnect"), this, &MainWindow::onDisconnect);
    }
    menu.addSeparator();
    menu.addAction(tr("Connections\u2026"), this, &MainWindow::onConnect);
    // Меню — над индикатором (он в самом низу окна)
    const QSize sh = menu.sizeHint();
    menu.exec(QPoint(globalPos.x(), globalPos.y() - sh.height()));
}

void MainWindow::onKeepAlive()
{
    if (!m_backend || m_reconnecting || m_currentProfile.type.isEmpty())
        return;
    if (!m_backend->keepAlive())
        startReconnect(); // заметили обрыв, пока окно простаивало — чиним в фоне
}

bool MainWindow::userCancelled() const
{
    auto *p = dynamic_cast<BackendProxy *>(m_backend);
    return p && p->lastCallCancelled();
}

void MainWindow::onTreeBackendDisconnected()
{
    if (userCancelled()) { // чтение папки отменили — не переспрашивать, а тихо переподключиться
        startReconnect();
        return;
    }
    if (ensureConnected())
        m_treePanel->refresh();
}

// ---------------------------------------------------------------------
// Подключение
// ---------------------------------------------------------------------

bool MainWindow::closeAllTabs()
{
    bool hasDirty = false;
    for (Pane *p : allPanes()) {
        for (int i = 0; i < p->count() && !hasDirty; ++i) {
            auto *v = qobject_cast<DocumentView *>(p->widget(i));
            if (v && v->isDirty())
                hasDirty = true;
        }
    }
    if (hasDirty) {
        auto btn = QMessageBox::question(this, tr("Unsaved Changes"),
            tr("There are unsaved changes in open tabs. Continue without saving them?"));
        if (btn != QMessageBox::Yes)
            return false;
    }
    for (Pane *p : allPanes()) {
        while (p->count() > 0) {
            auto *v = p->widget(0);
            p->removeTab(0);
            delete v;
        }
    }
    return true;
}

void MainWindow::onConnect()
{
    ConnectionManager mgr(this);
    // Пока диалог подключается — точка внизу тоже показывает ход подключения
    connect(&mgr, &ConnectionManager::connectStarted, this, [this](const ConnectionProfile &p) {
        m_connIndicator->setState(ConnectionIndicator::Connecting, tr("Connecting to %1").arg(p.name), tr("Starting\u2026"));
    });
    connect(&mgr, &ConnectionManager::connectStage, m_connIndicator, &ConnectionIndicator::setDetail);
    connect(&mgr, &ConnectionManager::connectEnded, this, [this](bool) { updateConnIndicator(); });
    if (mgr.exec() != QDialog::Accepted) {
        updateConnIndicator();
        return;
    }

    FileBackend *newBackend = mgr.takeBackend();

    if (!closeAllTabs()) {
        newBackend->disconnectBackend();
        delete newBackend;
        return;
    }

    activateBackend(newBackend, mgr.resultProfile(), mgr.rootPath(), mgr.displayName());
}

void MainWindow::activateBackend(FileBackend *backend, const ConnectionProfile &profile,
                                 const QString &root, const QString &displayName)
{
    if (m_backend) {
        m_backend->disconnectBackend();
        delete m_backend;
    }
    cancelReconnect();
    m_backend = new BackendProxy(backend); // вызовы — в своём потоке, окно не замирает
    m_remoteRoot = root;
    m_currentProfile = profile; // запоминаем для реконнекта, если соединение потом оборвётся
    resetToolConnection();
    m_treePanel->setBackend(m_backend, m_remoteRoot);

    m_connectionDisplayName = displayName;
    setConnectedState(true); // после имени — индикатор показывает новое подключение
    updateWindowTitle();
    updateStatusBar();
}

void MainWindow::onDisconnect()
{
    if (!closeAllTabs())
        return;

    cancelReconnect();
    if (m_backend) {
        m_backend->disconnectBackend();
        delete m_backend;
        m_backend = nullptr;
    }
    m_connectionDisplayName.clear();
    m_currentProfile = ConnectionProfile();
    m_currentProfile.type.clear();
    resetToolConnection();
    m_treePanel->clear();
    setConnectedState(false);
    updateWindowTitle();
    updateStatusBar();
}

void MainWindow::openStandaloneLocalFile(const QString &path)
{
    QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        QMessageBox::warning(this, tr("Error"), tr("File not found: %1").arg(path));
        return;
    }

    if (!closeAllTabs())
        return;

    if (m_backend) {
        m_backend->disconnectBackend();
        delete m_backend;
        m_backend = nullptr;
    }

    auto *backend = new LocalBackend();
    QString folder = info.absolutePath();
    if (!backend->connectToPath(folder)) {
        QMessageBox::warning(this, tr("Error"), backend->lastError());
        delete backend;
        return;
    }

    m_backend = new BackendProxy(backend);
    m_remoteRoot = folder;
    m_connectionDisplayName = folder;
    m_currentProfile = ConnectionProfile();
    m_currentProfile.type = QStringLiteral("local");
    m_currentProfile.name = folder;
    m_currentProfile.remoteDir = folder;
    resetToolConnection();
    m_treePanel->setBackend(m_backend, m_remoteRoot);
    setConnectedState(true);
    updateWindowTitle();

    openFile(info.absoluteFilePath(), info.size());
}

// ---------------------------------------------------------------------
// Дерево файлов -> вкладки
// ---------------------------------------------------------------------

void MainWindow::onFileActivated(const QString &path, qint64 sizeHint)
{
    openFile(path, sizeHint);
}

void MainWindow::onTreeContextMenu(const QString &path, bool isDir, const QPoint &globalPos)
{
    QMenu menu(this);
    const QString dir = isDir ? path : (path.isEmpty() ? m_remoteRoot : path.left(path.lastIndexOf(QLatin1Char('/'))));
    const bool isRoot = path.isEmpty() || path == m_remoteRoot;
    menu.addAction(tr("New File"), this, &MainWindow::onNewFile);
    menu.addAction(tr("New Folder"), this, &MainWindow::onNewFolder);
    menu.addSeparator();
    if (!isRoot) {
        QAction *rn = menu.addAction(tr("Rename…"), this, &MainWindow::renameSelected);
        rn->setShortcut(QKeySequence(Qt::Key_F2));
        QAction *del = menu.addAction(tr("Delete"), this, &MainWindow::onDeleteSelected);
        del->setShortcut(QKeySequence(QKeySequence::Delete));
    }
    if (!isDir && !path.isEmpty()) {
        menu.addAction(tr("Open as Hex"), this, [this, path]() {
            openFileAsHex(path, -1);
        });
    }
    menu.addSeparator();
    menu.addAction(tr("Upload Files Here…"), this, [this, dir] { uploadDialog(false, dir); });
    menu.addAction(tr("Upload Folder Here…"), this, [this, dir] { uploadDialog(true, dir); });
    if (!path.isEmpty())
        menu.addAction(isDir ? tr("Download Folder…") : tr("Download…"), this,
                       [this, path, isDir] { downloadRemote(path, isDir); });
    menu.addSeparator();
    if (!path.isEmpty()) {
        menu.addAction(tr("Copy Path"), this, [path] { QApplication::clipboard()->setText(path); });
        menu.addAction(tr("Copy Name"), this, [path] { QApplication::clipboard()->setText(QFileInfo(path).fileName()); });
        menu.addAction(tr("Find in This Folder…"), this, [this, dir] {
            findInFiles();
            if (auto *v = qobject_cast<FindInFilesView *>(m_bottom->findTool(QStringLiteral("findinfiles"))))
                v->setFolder(dir);
        });
        menu.addSeparator();
    }
    menu.addAction(tr("Refresh"), this, &MainWindow::onRefresh);
    menu.exec(globalPos);
}

void MainWindow::openFile(const QString &path, qint64 sizeHint)
{
    if (!ensureConnected())
        return;

    // Уже открыт (в любой области/панели)? Просто переключаемся на вкладку.
    if (DocumentView *existing = findOpenView(path)) {
        revealView(existing);
        return;
    }

    Pane *pane = activePane();
    if (!pane)
        return;
    DocumentView *view = ViewerRegistry::instance().create(path, pane);
    if (!view)
        return;

    if (auto *tev = qobject_cast<TextEditorView *>(view))
        tev->applyTheme(m_currentTheme);

    if (!withReconnect([&] { return view->loadFromBackend(m_backend, path, sizeHint); })) {
        delete view;
        return;
    }

    connect(view, &DocumentView::statusChanged, this, &MainWindow::updateStatusBar);
    connect(view, &DocumentView::dirtyChanged, this, [this, view](bool) { updateTabTitle(view); });
    watchView(view);

    int idx = pane->addTab(view, QFileInfo(path).fileName());
    pane->setTabToolTip(idx, path);
    pane->setCurrentIndex(idx);
    updateTabTitle(view);
}

void MainWindow::openFileAsHex(const QString &path, qint64 sizeHint)
{
    if (DocumentView *existing = findOpenView(path, true)) {
        revealView(existing);
        return;
    }

    Pane *pane = activePane();
    if (!pane)
        return;
    DocumentView *view = new HexView(pane);
    if (!view->loadFromBackend(m_backend, path, sizeHint)) {
        delete view;
        return;
    }

    connect(view, &DocumentView::statusChanged, this, &MainWindow::updateStatusBar);
    watchView(view);

    int idx = pane->addTab(view, tr("%1 (Hex)").arg(QFileInfo(path).fileName()));
    pane->setTabToolTip(idx, path);
    pane->setCurrentIndex(idx);
}

void MainWindow::updateTabTitle(DocumentView *view)
{
    Pane *pane = paneOf(view);
    const int idx = pane ? pane->indexOf(view) : -1;
    if (idx < 0)
        return;
    QString name = QFileInfo(view->displayPath()).fileName();
    pane->setTabText(idx, view->isDirty() ? name + " *" : name);
    pane->setTabToolTip(idx, view->displayPath());
}

DocumentView *MainWindow::currentView() const
{
    Pane *pane = activePane();
    return pane ? qobject_cast<DocumentView *>(pane->currentWidget()) : nullptr;
}

void MainWindow::onTabChanged(int index)
{
    Q_UNUSED(index);
    updateStatusBar();
    if (DocumentView *v = currentView())
        checkView(v); // перешли на вкладку — не изменился ли файл, пока она была скрыта
}

void MainWindow::closeTab(Pane *pane, int index)
{
    auto *view = qobject_cast<DocumentView *>(pane->widget(index));
    if (view && view->isDirty()) {
        auto btn = QMessageBox::question(this, tr("Unsaved Changes"),
            tr("\"%1\" has unsaved changes. Close without saving?")
                .arg(QFileInfo(view->displayPath()).fileName()));
        if (btn != QMessageBox::Yes)
            return;
    }
    pane->removeTab(index);
    delete view;
    updateStatusBar();
}

// ---------------------------------------------------------------------
// Создание / удаление файлов и папок
// ---------------------------------------------------------------------

void MainWindow::onNewFile()
{
    if (!ensureConnected()) return;

    bool isDir = false;
    QString base = m_treePanel->selectedPath(&isDir);
    if (base.isEmpty()) base = m_remoteRoot;
    if (!isDir) base = base.left(base.lastIndexOf('/'));

    bool ok = false;
    QString name = QInputDialog::getText(this, tr("New File"), tr("File name:"), QLineEdit::Normal, "", &ok);
    if (!ok || name.isEmpty()) return;

    QString fullPath = base + "/" + name;
    if (!withReconnect([&] { return m_backend->createEmptyFile(fullPath); })) {
        if (m_backend && m_backend->isConnected())
            QMessageBox::warning(this, tr("Error"), m_backend->lastError());
        return;
    }
    m_treePanel->refresh();
}

void MainWindow::onNewFolder()
{
    if (!ensureConnected()) return;

    bool isDir = false;
    QString base = m_treePanel->selectedPath(&isDir);
    if (base.isEmpty()) base = m_remoteRoot;
    if (!isDir) base = base.left(base.lastIndexOf('/'));

    bool ok = false;
    QString name = QInputDialog::getText(this, tr("New Folder"), tr("Folder name:"), QLineEdit::Normal, "", &ok);
    if (!ok || name.isEmpty()) return;

    QString fullPath = base + "/" + name;
    if (!withReconnect([&] { return m_backend->createDir(fullPath); })) {
        if (m_backend && m_backend->isConnected())
            QMessageBox::warning(this, tr("Error"), m_backend->lastError());
        return;
    }
    m_treePanel->refresh();
}

void MainWindow::onDeleteSelected()
{
    if (!ensureConnected()) return;

    bool isDir = false;
    QString path = m_treePanel->selectedPath(&isDir);
    if (path.isEmpty()) return;

    auto btn = QMessageBox::question(this, tr("Confirm"),
        isDir ? tr("Delete folder \"%1\"?").arg(path) : tr("Delete file \"%1\"?").arg(path));
    if (btn != QMessageBox::Yes) return;

    const bool ok = withReconnect([&] { return isDir ? m_backend->removeDirRecursive(path) : m_backend->removeFile(path); });
    if (!ok) {
        if (m_backend && m_backend->isConnected())
            QMessageBox::warning(this, tr("Error"), m_backend->lastError());
        return;
    }

    // Закрываем вкладки, относящиеся к удалённому файлу/папке, без вопроса
    // о сохранении — файла больше не существует, сохранять уже некуда.
    for (Pane *pane : allPanes()) {
        for (int i = pane->count() - 1; i >= 0; --i) {
            auto *v = qobject_cast<DocumentView *>(pane->widget(i));
            if (!v) continue;
            QString p = v->displayPath();
            if (p == path || (isDir && p.startsWith(path + "/"))) {
                pane->removeTab(i);
                delete v;
            }
        }
    }

    m_treePanel->refresh();
}

void MainWindow::onRefresh()
{
    if (!ensureConnected()) return;
    m_treePanel->refresh();
}

// ---------------------------------------------------------------------
// Сохранение
// ---------------------------------------------------------------------

void MainWindow::onSave()
{
    DocumentView *view = currentView();
    if (!view || !view->canSave())
        return;

    if (view->displayPath().isEmpty()) {
        onSaveAs();
        return;
    }

    if (saveView(view))
        flashStatus(tr("Saved: %1").arg(view->displayPath()), 3000);
}

bool MainWindow::saveView(DocumentView *view)
{
    if (!confirmOverwrite(view))
        return false;
    if (!withReconnect([&] { return view->saveToBackend(m_backend, view->displayPath()); }))
        return false;
    if (auto *tev = qobject_cast<TextEditorView *>(view))
        tev->hideExternalChange();
    stampView(view); // теперь на сервере — наша версия
    updateTabTitle(view);
    updateStatusBar();
    return true;
}

void MainWindow::onSaveAs()
{
    DocumentView *view = currentView();
    if (!view || !view->canSave())
        return;

    if (!ensureConnected())
        return;

    bool isDir = false;
    QString base = m_treePanel->selectedPath(&isDir);
    if (base.isEmpty()) base = m_remoteRoot;
    if (!isDir && !base.isEmpty()) base = base.left(base.lastIndexOf('/'));

    bool ok = false;
    QString name = QInputDialog::getText(this, tr("Save As"), tr("Path:"),
                                          QLineEdit::Normal, base + "/new_file.txt", &ok);
    if (!ok || name.isEmpty()) return;

    if (view->saveToBackend(m_backend, name)) {
        stampView(view);
        updateTabTitle(view);
        updateStatusBar();
        m_treePanel->refresh();
        flashStatus(tr("Saved: %1").arg(name), 3000);
    }
}

// ---------------------------------------------------------------------
// Импорт / экспорт сохранённых подключений
// ---------------------------------------------------------------------

void MainWindow::onImportFileZilla()
{
    QString path = QFileDialog::getOpenFileName(this, tr("Import from FileZilla"),
                                                  QString(), tr("FileZilla export (*.xml)"));
    if (path.isEmpty())
        return;

    QString error;
    QVector<ConnectionProfile> imported = ConnectionStore::importFromFileZillaXml(path, &error);
    if (imported.isEmpty()) {
        QMessageBox::warning(this, tr("Import Error"),
            error.isEmpty() ? tr("No connections found in the file.") : error);
        return;
    }

    QVector<ConnectionProfile> all = ConnectionStore::loadAll();
    for (const auto &p : imported)
        all.push_back(p);
    ConnectionStore::saveAll(all);

    QMessageBox::information(this, tr("Import Complete"),
        tr("Imported %n connection(s) from FileZilla.", "", imported.size()));
}

void MainWindow::onImportPutty()
{
    QString error;
    QVector<ConnectionProfile> imported = ConnectionStore::importFromPuttyRegistry(&error);
    if (imported.isEmpty()) {
        QMessageBox::warning(this, tr("Import Error"),
            error.isEmpty() ? tr("No PuTTY sessions found.") : error);
        return;
    }

    QVector<ConnectionProfile> all = ConnectionStore::loadAll();
    for (const auto &p : imported)
        all.push_back(p);
    ConnectionStore::saveAll(all);

    QMessageBox::information(this, tr("Import Complete"),
        tr("Imported %n connection(s) from PuTTY.\n\n"
           "Note: PuTTY does not store passwords in the registry — you'll need to "
           "enter a password (or point to a key) the first time you connect.",
           "", imported.size()));
}

void MainWindow::onExportFileZilla()
{
    QVector<ConnectionProfile> all = ConnectionStore::loadAll();
    if (all.isEmpty()) {
        QMessageBox::information(this, tr("Export"), tr("No saved connections to export."));
        return;
    }

    QString path = QFileDialog::getSaveFileName(this, tr("Export to FileZilla"),
                                                  "filezilla_export.xml", tr("FileZilla export (*.xml)"));
    if (path.isEmpty())
        return;

    QString error;
    if (!ConnectionStore::exportToFileZillaXml(all, path, &error)) {
        QMessageBox::warning(this, tr("Export Error"), error);
        return;
    }

    QMessageBox::information(this, tr("Export Complete"), tr("Connections exported to:\n%1").arg(path));
}

void MainWindow::onExportPutty()
{
    QVector<ConnectionProfile> all = ConnectionStore::loadAll();
    if (all.isEmpty()) {
        QMessageBox::information(this, tr("Export"), tr("No saved connections to export."));
        return;
    }

    auto btn = QMessageBox::question(this, tr("Export to PuTTY"),
        tr("This will write your saved SSH connections directly into the Windows registry "
           "(PuTTY's session storage). Continue?"));
    if (btn != QMessageBox::Yes)
        return;

    QString error;
    if (!ConnectionStore::exportToPuttyRegistry(all, &error)) {
        QMessageBox::warning(this, tr("Export Error"), error);
        return;
    }

    QMessageBox::information(this, tr("Export Complete"),
        tr("SSH connections exported to PuTTY's session list.\n\n"
           "Note: passwords are not exported — PuTTY does not store them for security reasons."));
}

// ---------------------------------------------------------------------
// Язык / тема
// ---------------------------------------------------------------------

bool MainWindow::installTranslatorForLanguage(const QString &code)
{
    for (QTranslator *t : std::as_const(m_translators)) {
        QApplication::removeTranslator(t);
        delete t;
    }
    m_translators.clear();
    if (m_qtTranslator) {
        QApplication::removeTranslator(m_qtTranslator);
        delete m_qtTranslator;
        m_qtTranslator = nullptr;
    }

    // Arabic-script languages: the whole window is mirrored; code, terminals and
    // hex stay left-to-right (they set their own direction)
    QApplication::setLayoutDirection(isRightToLeftLanguage(code) ? Qt::RightToLeft : Qt::LeftToRight);

    if (code == "en")
        return true; // английский — исходный язык, переводчик не нужен

    // The language first, then its fallbacks (Bhojpuri → Hindi …), then English
    QStringList chain{code};
    chain += languageFallbacks(code);

    // Перевод самого Qt (кнопки QDialogButtonBox, QMessageBox, диалоги файлов):
    // рядом с программой (windeployqt кладёт qtbase_*.qm), в установке Qt, во встроенных ресурсах.
    // The first language of the chain that Qt has a translation for.
    for (const QString &c : std::as_const(chain)) {
        auto *qt = new QTranslator(this);
        const QString qtName = QStringLiteral("qtbase_") + qtTranslationCode(c);
        if (qt->load(qtName, QApplication::applicationDirPath() + QStringLiteral("/translations"))
            || qt->load(qtName, QLibraryInfo::path(QLibraryInfo::TranslationsPath))
            || qt->load(qtName, QStringLiteral(":/translations"))) {
            QApplication::installTranslator(qt);
            m_qtTranslator = qt;
            break;
        }
        delete qt;
    }

    // Qt asks the most recently installed translator first: install the chain from its end
    bool primaryLoaded = false;
    for (int i = chain.size() - 1; i >= 0; --i) {
        const QString &c = chain.at(i);
        auto *t = new QTranslator(this);
        const QString file = QStringLiteral("ssheditor_") + c + QStringLiteral(".qm");
        if (t->load(QApplication::applicationDirPath() + "/translations/" + file)
            || t->load(":/translations/" + file)) {
            QApplication::installTranslator(t);
            m_translators.append(t);
            if (i == 0)
                primaryLoaded = true;
        } else {
            delete t;
        }
    }
    return primaryLoaded || !m_translators.isEmpty();
}

void MainWindow::retranslateUi()
{
    menuBar()->clear();

    if (m_toolbar) {
        removeToolBar(m_toolbar);
        delete m_toolbar;
        m_toolbar = nullptr;
    }

    buildActions();
    setConnectedState(m_backend && m_backend->isConnected());

    updateStatusBar();
    updateWindowTitle();
}

void MainWindow::updateWindowTitle()
{
    DocumentView *view = currentView();
    if (view && !view->displayPath().isEmpty())
        setWindowTitle(tr("Core Code — %1").arg(view->displayPath()));
    else if (m_backend && m_backend->isConnected() && !m_connectionDisplayName.isEmpty())
        setWindowTitle(tr("Core Code — %1").arg(m_connectionDisplayName));
    else
        setWindowTitle(tr("Core Code"));
}

void MainWindow::onThemeSelected(int index)
{
    const QString id = m_themeCombo->itemData(index).toString();
    QSettings().setValue("ui/theme", id);
    applyTheme(id);
}

void MainWindow::setLanguage(const QString &code)
{
    QSettings().setValue("ui/language", code);
    installTranslatorForLanguage(code);
    retranslateUi();
}

void MainWindow::applyTheme(const QString &themeId)
{
    m_themeId = themeId;
    m_currentTheme = ThemeManager::load(themeId);
    m_darkTheme = m_currentTheme.isDark;
    const Theme &t = m_currentTheme;

    // Ссылки (чат, подсказки) и выделение — цветами темы: иначе тёмно-синяя
    // ссылка по умолчанию почти не видна на тёмном фоне
    QPalette pal = QApplication::palette();
    pal.setColor(QPalette::Link, t.syntaxKeyword);
    pal.setColor(QPalette::LinkVisited, t.syntaxPreprocessor);
    pal.setColor(QPalette::Highlight, t.editorSelectionBackground);
    pal.setColor(QPalette::HighlightedText, t.editorSelectionForeground);
    pal.setColor(QPalette::Window, t.windowBackground);
    pal.setColor(QPalette::WindowText, t.windowForeground);
    pal.setColor(QPalette::Base, t.panelBackground);
    pal.setColor(QPalette::Text, t.windowForeground);
    pal.setColor(QPalette::Button, t.panelBackground);
    pal.setColor(QPalette::ButtonText, t.windowForeground);
    pal.setColor(QPalette::ToolTipBase, t.panelBackground);
    pal.setColor(QPalette::ToolTipText, t.windowForeground);
    pal.setColor(QPalette::PlaceholderText, t.marginForeground);
    QApplication::setPalette(pal);

    // Красим "родной" Qt-интерфейс через QSS. Сам текстовый редактор
    // (Scintilla) эти стили не видит вообще — у него собственный движок
    // отрисовки, не связанный с Qt-стилями, поэтому его красим отдельно,
    // ниже, вызовом applyTheme() у каждой открытой текстовой вкладки.
    setStyleSheet(QString(R"(
        QWidget { background-color: %1; color: %2; }
        QMenuBar, QMenu { background-color: %1; color: %2; }
        QMenu::item:selected { background-color: %3; }
        QToolBar { background-color: %4; border: none; }
        QTreeView { background-color: %5; color: %6; border: none; }
        QTreeView::item:selected { background-color: %3; }
        QTabBar::tab { background-color: %4; color: %2; padding: 6px 12px; border-top: 2px solid transparent; }
        QTabBar::tab:selected { background-color: %1; }
        Pane[active="true"] QTabBar::tab:selected { border-top: 2px solid %8; }
        Pane QToolButton { background-color: transparent; border: none; padding: 2px 6px; }
        Pane QToolButton:hover { background-color: %3; }
        Pane QToolButton::menu-indicator { image: none; }
        QStatusBar { background-color: %4; color: %2; }
        QLineEdit, QSpinBox, QComboBox { background-color: %4; color: %2; border: 1px solid %7; padding: 1px 4px; }
        QLineEdit:focus, QSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus, QTextEdit:focus { border: 1px solid %8; }
        QComboBox QAbstractItemView { background-color: %4; color: %2; selection-background-color: %3; selection-color: %2; border: 1px solid %7; outline: none; }
        QComboBoxPrivateContainer { background-color: %4; border: 1px solid %7; }
        QComboBox { combobox-popup: 0; }
        QComboBox QAbstractItemView::item { background-color: %4; color: %2; min-height: 1.6em; padding: 0 6px; }
        QComboBox QAbstractItemView::item:selected { background-color: %3; }
        QPlainTextEdit { background-color: %1; color: %2; }
        QSplitter::handle:horizontal { background-color: %7; width: 4px; }
        QSplitter::handle:horizontal:hover { background-color: %3; }
        QSplitter::handle:vertical { background-color: %7; height: 4px; }
        QSplitter::handle:vertical:hover { background-color: %3; }
        #workspaceDock { background-color: %4; border-top: 1px solid %7; }
        #workspaceDock QToolButton { background-color: transparent; border: none; font-size: 16px; }
        #workspaceDock QToolButton:hover { background-color: %3; }
        #rightPanel { background-color: %4; border-left: 1px solid %7; }
        #rightPanel QTabBar::tab { padding: 5px 14px; }
        #chatPanel { background-color: %4; }
        #chatHeader { background-color: %4; color: %2; padding: 8px 12px; font-weight: bold; border-bottom: 1px solid %7; }
        #chatPlaceholder { background-color: %4; color: %9; padding: 16px; }
        #bottomPanel { background-color: %1; }
        #paneHint { background-color: %1; color: %9; }
    )")
        .arg(t.windowBackground.name(), t.windowForeground.name(), t.treeSelectionBackground.name(),
             t.panelBackground.name(), t.treeBackground.name(), t.treeForeground.name(),
             t.border.name(), t.editorSelectionBackground.name(), t.marginForeground.name()));

    // У каждой открытой текстовой вкладки — своя пара QsciScintilla/лексер,
    // нужно перекрасить все разом, а не только активную.
    for (Pane *pane : allPanes()) {
        for (int i = 0; i < pane->count(); ++i) {
            if (auto *tev = qobject_cast<TextEditorView *>(pane->widget(i)))
                tev->applyTheme(t);
        }
    }

    for (ToolView *tv : allTools())
        tv->applyTheme(t);

    updateThemeSelector();
}

void MainWindow::updateThemeSelector()
{
    if (!m_themeCombo)
        return;
    QSignalBlocker block(m_themeCombo);
    m_themeCombo->clear();
    for (const QString &id : ThemeManager::ids())
        m_themeCombo->addItem(ThemeManager::displayName(id), id);
    m_themeCombo->setCurrentIndex(qMax(0, m_themeCombo->findData(m_themeId)));
    m_themeCombo->setToolTip(tr("Theme"));
    m_themeCombo->setAccessibleName(tr("Theme"));
    m_a11yButton->setToolTip(tr("Accessibility and appearance: text size, contrast, zoom"));
    m_a11yButton->setAccessibleName(tr("Accessibility and appearance"));
}

// ---------------------------------------------------------------------
// Статус-бар
// ---------------------------------------------------------------------

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // Ctrl + колесо — масштаб области под курсором (код, дерево, чат, нижняя панель)
    if (event->type() == QEvent::Wheel) {
        auto *we = static_cast<QWheelEvent *>(event);
        auto *w = qobject_cast<QWidget *>(watched);
        if ((we->modifiers() & Qt::ControlModifier) && w && w->window() == this && we->angleDelta().y() != 0) {
            const int area = areaOf(w);
            if (area >= 0) {
                m_wheelAccum += we->angleDelta().y();
                while (qAbs(m_wheelAccum) >= 120) { // тачпады шлют мелкие шаги
                    zoomArea(area, m_wheelAccum > 0 ? 1 : -1);
                    m_wheelAccum += m_wheelAccum > 0 ? -120 : 120;
                }
                return true;
            }
        }
    }
    if (watched == m_statusCharsetEol && event->type() == QEvent::MouseButtonPress) {
        if (DocumentView *view = currentView()) {
            if (view->supportsEolMenu())
                view->showEolMenu();
        }
        return true;
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::updateStatusBar()
{
    DocumentView *view = currentView();

    if (!view) {
        m_statusLenLines->clear();
        m_statusLnCol->clear();
        m_statusCharsetEol->clear();
        return;
    }

    m_statusLenLines->setText(view->statusSummary());

    QString cursor = view->cursorSummary();
    m_statusLnCol->setVisible(!cursor.isEmpty());
    m_statusLnCol->setText(cursor);

    QString eol = view->eolSummary();
    m_statusCharsetEol->setVisible(!eol.isEmpty());
    m_statusCharsetEol->setText(eol);
    m_statusCharsetEol->setCursor(view->supportsEolMenu() ? Qt::PointingHandCursor : Qt::ArrowCursor);

    m_actSave->setEnabled(view->canSave());
    m_actSaveAs->setEnabled(view->canSave());

    updateWindowTitle();
}

// ---------------------------------------------------------------------
// Рабочие области: до 4 панелей со вкладками, переключение плитками внизу
// ---------------------------------------------------------------------

QList<Pane *> MainWindow::allPanes() const
{
    QList<Pane *> out;
    for (Workspace *ws : m_workspaces)
        out += ws->panes();
    return out;
}

Pane *MainWindow::activePane() const
{
    return m_ws ? m_ws->activePane() : nullptr;
}

Pane *MainWindow::paneOf(QWidget *w) const
{
    for (QWidget *x = w; x; x = x->parentWidget()) {
        if (auto *p = qobject_cast<Pane *>(x))
            return p;
    }
    return nullptr;
}

DocumentView *MainWindow::findOpenView(const QString &path, bool hexOnly) const
{
    for (Pane *p : allPanes()) {
        for (int i = 0; i < p->count(); ++i) {
            auto *v = qobject_cast<DocumentView *>(p->widget(i));
            if (v && v->displayPath() == path && (!hexOnly || qobject_cast<HexView *>(v)))
                return v;
        }
    }
    return nullptr;
}

void MainWindow::revealView(DocumentView *view)
{
    Pane *pane = paneOf(view);
    Workspace *ws = pane ? workspaceOf(pane) : nullptr;
    if (!ws)
        return;
    switchToWorkspace(ws);
    ws->setActivePane(pane);
    pane->setCurrentWidget(view);
}

Workspace *MainWindow::newWorkspace()
{
    constexpr int kMaxWorkspaces = 12;
    if (m_workspaces.size() >= kMaxWorkspaces)
        return nullptr;

    // Цвет — первый из палитры, не занятый другой областью
    const QList<QColor> pal = Workspace::palette();
    QColor color = pal.at(m_workspaceCounter % pal.size());
    for (const QColor &c : pal) {
        bool used = false;
        for (Workspace *w : std::as_const(m_workspaces))
            used = used || (w->color == c);
        if (!used) { color = c; break; }
    }

    auto *ws = new Workspace(tr("Workspace %1").arg(++m_workspaceCounter), color);
    connect(ws, &Workspace::paneAdded, this, &MainWindow::setupPane);
    connect(ws, &Workspace::layoutChanged, this, &MainWindow::refreshDock);
    connect(ws, &Workspace::activePaneChanged, this, [this](Pane *) { updateStatusBar(); });
    ws->addPane();

    m_workspaces << ws;
    m_stack->addWidget(ws);
    switchToWorkspace(ws);
    return ws;
}

void MainWindow::setupPane(Pane *pane)
{
    connect(pane, &QTabWidget::currentChanged, this, &MainWindow::onTabChanged);
    connect(pane, &QTabWidget::tabCloseRequested, this, [this, pane](int i) { closeTab(pane, i); });
    connect(pane, &Pane::tabContextMenuRequested, this, &MainWindow::onTabContextMenu);
}

void MainWindow::switchToWorkspace(Workspace *ws)
{
    if (!ws || !m_workspaces.contains(ws))
        return;
    m_ws = ws;
    m_stack->setCurrentWidget(ws);
    refreshDock();
    if (Pane *p = ws->activePane()) {
        if (p->currentWidget())
            p->currentWidget()->setFocus();
    }
    updateStatusBar();
}

void MainWindow::switchWorkspaceBy(int step)
{
    if (m_workspaces.size() < 2 || !m_ws)
        return;
    const int n = m_workspaces.size();
    const int i = m_workspaces.indexOf(m_ws);
    switchToWorkspace(m_workspaces.at(((i + step) % n + n) % n));
}

void MainWindow::closeWorkspace(Workspace *ws)
{
    if (!ws || m_workspaces.size() <= 1)
        return;

    bool hasDirty = false;
    for (Pane *p : ws->panes()) {
        for (int i = 0; i < p->count() && !hasDirty; ++i) {
            auto *v = qobject_cast<DocumentView *>(p->widget(i));
            hasDirty = v && v->isDirty();
        }
    }
    if (hasDirty) {
        auto btn = QMessageBox::question(this, tr("Unsaved Changes"),
            tr("Workspace \"%1\" has unsaved changes. Close it without saving?").arg(ws->name));
        if (btn != QMessageBox::Yes)
            return;
    }

    const int idx = m_workspaces.indexOf(ws);
    m_workspaces.removeOne(ws);
    m_stack->removeWidget(ws);
    delete ws;
    m_ws = nullptr;
    switchToWorkspace(m_workspaces.at(qMax(0, idx - 1)));
}

void MainWindow::renameWorkspace(Workspace *ws)
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename Workspace"), tr("Name:"),
                                               QLineEdit::Normal, ws->name, &ok).trimmed();
    if (ok && !name.isEmpty()) {
        ws->name = name;
        refreshDock();
    }
}

void MainWindow::refreshDock()
{
    m_dock->setWorkspaces(m_workspaces, m_ws);
    m_dock->setCloseEnabled(m_workspaces.size() > 1);
    m_dock->setAddEnabled(m_workspaces.size() < 12);
}

void MainWindow::onTabContextMenu(Pane *pane, int index, const QPoint &globalPos)
{
    Workspace *ws = workspaceOf(pane);
    if (!ws)
        return;

    QMenu menu(this);
    const QList<Pane *> panes = ws->panes();
    for (int k = 0; k < panes.size(); ++k) {
        Pane *target = panes.at(k);
        if (target == pane)
            continue;
        menu.addAction(tr("Move to Pane %1").arg(k + 1), this, [ws, pane, target, index] {
            QWidget *w = pane->widget(index);
            const QString text = pane->tabText(index);
            const QString tip = pane->tabToolTip(index);
            pane->removeTab(index);
            const int ni = target->addTab(w, text);
            target->setTabToolTip(ni, tip);
            ws->setActivePane(target);
            target->setCurrentIndex(ni);
        });
    }
    if (!menu.isEmpty())
        menu.addSeparator();
    menu.addAction(tr("Close"), this, [this, pane, index] { closeTab(pane, index); });
    menu.exec(globalPos);
}

void MainWindow::onFocusChanged(QWidget *, QWidget *now)
{
    // Фокус в редакторе (или другом виджете панели) делает эту панель активной
    if (!now)
        return;
    Pane *p = paneOf(now);
    if (!p)
        return;
    Workspace *ws = workspaceOf(p);
    if (ws && ws == m_ws)
        ws->setActivePane(p);
}

// ---------------------------------------------------------------------
// Инструменты: отдельное подключение, нижняя панель, вкладки без файла
// ---------------------------------------------------------------------

ConnectionProfile MainWindow::currentProfile() const
{
    if (!m_currentProfile.type.isEmpty())
        return m_currentProfile;
    // Файл открыт «сам по себе» (аргумент командной строки): подключения-
    // профиля нет, но есть локальная папка.
    ConnectionProfile p;
    if (m_backend && m_backend->isDirectAccess()) {
        p.type = QStringLiteral("local");
        p.remoteDir = m_remoteRoot;
    } else {
        p.type.clear();
    }
    return p;
}

BackendWorker *MainWindow::toolConnection()
{
    if (!m_backend)
        return nullptr;
    if (!m_toolWorker) {
        const ConnectionProfile p = currentProfile();
        if (p.type.isEmpty())
            return nullptr;
        m_toolWorker = new BackendWorker(p, this);
        m_toolWorker->start();
    }
    return m_toolWorker;
}

void MainWindow::resetToolConnection()
{
    if (m_toolWorker) {
        delete m_toolWorker; // дожидается текущей команды; её результат отбрасывается
        m_toolWorker = nullptr;
    }
    for (ToolView *tv : allTools())
        tv->connectionReset();
}

void MainWindow::restoreToolConnection()
{
    if (m_toolWorker) {
        delete m_toolWorker; // работал через оборванное соединение
        m_toolWorker = nullptr;
    }
    for (ToolView *tv : allTools())
        tv->connectionRestored();
}

QString MainWindow::currentDirectory() const
{
    if (DocumentView *v = currentView()) {
        if (!v->displayPath().isEmpty())
            return QFileInfo(v->displayPath()).path();
    }
    return m_remoteRoot;
}

QList<ToolView *> MainWindow::allTools() const
{
    QList<ToolView *> out;
    for (Pane *p : allPanes())
        for (int i = 0; i < p->count(); ++i)
            if (auto *tv = qobject_cast<ToolView *>(p->widget(i)))
                out << tv;
    if (m_bottom)
        out += m_bottom->tools();
    if (m_rightPanel)
        for (QWidget *w : m_rightPanel->pages())
            if (auto *tv = qobject_cast<ToolView *>(w))
                out << tv;
    return out;
}

void MainWindow::setBottomVisible(bool on)
{
    if (on == m_bottom->isVisibleTo(this) && !on)
        return;
    m_bottom->setVisible(on);
    if (on) {
        const int h = m_centerSplit->height();
        m_centerSplit->setSizes({h * 2 / 3, h / 3});
    }
    if (m_actBottom && m_actBottom->isChecked() != on) {
        QSignalBlocker b(m_actBottom);
        m_actBottom->setChecked(on);
    }
}

void MainWindow::openTool(const QString &id)
{
    const ToolInfo *info = ToolRegistry::instance().find(id);
    if (!info || !info->create)
        return;

    // Один экземпляр на инструмент: если уже открыт — просто показываем
    for (ToolView *tv : allTools()) {
        if (info->multi || tv->toolId() != id)
            continue;
        if (tv->parentWidget() && m_bottom->indexOf(tv) >= 0) {
            setBottomVisible(true);
            m_bottom->setCurrentWidget(tv);
        } else {
            revealView(tv);
        }
        return;
    }

    if (info->placement == ToolInfo::Side) { // вкладка правой панели — одна на инструмент
        showRightPanel(id);
        return;
    }

    QWidget *parentWidget = info->placement == ToolInfo::Bottom ? static_cast<QWidget *>(m_bottom)
                                                                : static_cast<QWidget *>(activePane());
    ToolView *view = info->create(this, parentWidget); // ToolHost* из private-базы — внутри класса можно
    if (!view)
        return;
    view->applyTheme(m_currentTheme);
    QTimer::singleShot(0, this, [this, bottom = info->placement == ToolInfo::Bottom] {
        applyAreaZoom(bottom ? UiZoom::Bottom : UiZoom::Center); // новый инструмент — в масштаб своей области
    });

    if (info->placement == ToolInfo::Bottom) {
        m_bottom->addToolTab(view);
        setBottomVisible(true);
        view->setFocus();
    } else {
        Pane *pane = activePane();
        if (!pane) {
            delete view;
            return;
        }
        const int idx = pane->addTab(view, view->toolTitle());
        pane->setCurrentIndex(idx);
    }
    connect(view, &DocumentView::statusChanged, this, &MainWindow::updateStatusBar);
}

// ---------------------------------------------------------------------
// Чат с ИИ: что он видит и что может попросить
// ---------------------------------------------------------------------

QString MainWindow::aiConnectionName() const
{
    return (m_backend && m_backend->isConnected()) ? m_connectionDisplayName : QString();
}

QString MainWindow::aiCurrentFile() const
{
    DocumentView *v = currentView();
    return v ? v->displayPath() : QString();
}

QString MainWindow::aiSelectedText() const
{
    auto *tev = qobject_cast<TextEditorView *>(currentView());
    return tev ? tev->selectedText() : QString();
}

QStringList MainWindow::aiOpenFiles() const
{
    QStringList out;
    for (Pane *p : allPanes())
        for (int i = 0; i < p->count(); ++i)
            if (auto *v = qobject_cast<DocumentView *>(p->widget(i)))
                if (!v->displayPath().isEmpty() && !out.contains(v->displayPath()))
                    out << v->displayPath() + (v->isDirty() ? QStringLiteral(" (unsaved changes)") : QString());
    return out;
}

bool MainWindow::aiIsFileDirty(const QString &path) const
{
    DocumentView *v = findOpenView(path);
    return v && v->isDirty();
}

void MainWindow::aiOpenFile(const QString &path, int line)
{
    openFile(path, -1);
    if (auto *tev = qobject_cast<TextEditorView *>(findOpenView(path)))
        tev->goToLine(line);
}

void MainWindow::aiFileChanged(const QString &path)
{
    // Открытая вкладка без своих правок — перечитываем, чтобы показать изменения ИИ
    if (DocumentView *v = findOpenView(path))
        checkView(v); // без своих правок — перечитается, с правками — покажет полосу
    if (m_backend && m_backend->isConnected())
        m_treePanel->refresh();
}

void MainWindow::openPathFromChat(const QString &localPath)
{
    // Ссылки в чате ведут на локальные файлы (вложения). Если открыта локальная
    // папка и файл в ней — открываем во вкладке, иначе — программой системы.
    if (m_currentProfile.type == QLatin1String("local") || (m_backend && m_backend->isDirectAccess())) {
        const QString root = QDir::cleanPath(m_remoteRoot);
        const QString p = QDir::cleanPath(localPath);
        if (p.startsWith(root, Qt::CaseInsensitive) && QFileInfo(p).isFile()) {
            openFile(p, QFileInfo(p).size());
            return;
        }
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(localPath));
}

// ---------------------------------------------------------------------
// Поиск, кодировка, шрифт
// ---------------------------------------------------------------------

TextEditorView *MainWindow::currentTextView() const
{
    return qobject_cast<TextEditorView *>(currentView());
}

void MainWindow::findInFiles()
{
    const QString sel = currentTextView() ? currentTextView()->selectedText() : QString();
    openTool(QStringLiteral("findinfiles"));
    if (auto *v = qobject_cast<FindInFilesView *>(m_bottom->findTool(QStringLiteral("findinfiles"))))
        v->setQuery(sel);
}

void MainWindow::goToLine()
{
    if (auto *hv = qobject_cast<HexView *>(currentView())) { // в hex — переход к смещению
        hv->goToOffsetDialog();
        return;
    }
    TextEditorView *v = currentTextView();
    if (!v)
        return;
    bool ok = false;
    const int line = QInputDialog::getInt(this, tr("Go to Line"), tr("Line (1\u2013%1):").arg(v->lineCount()),
                                          v->currentLine(), 1, qMax(1, v->lineCount()), 1, &ok);
    if (ok)
        v->goToLine(line);
}

void MainWindow::fillEncodingMenu(QMenu *menu)
{
    menu->clear();
    TextEditorView *v = currentTextView();
    QMenu *reopen = menu->addMenu(tr("Reopen with Encoding"));
    QMenu *convert = menu->addMenu(tr("Convert to Encoding"));
    reopen->setEnabled(v);
    convert->setEnabled(v);
    if (!v)
        return;
    for (const TextCodec::Info &e : TextCodec::all()) {
        QAction *r = reopen->addAction(e.label);
        r->setCheckable(true);
        r->setChecked(e.id == v->encoding());
        connect(r, &QAction::triggered, this, [this, v, id = e.id] {
            v->reopenWithEncoding(id);
            updateStatusBar();
        });
        QAction *c = convert->addAction(e.label);
        c->setCheckable(true);
        c->setChecked(e.id == v->encoding());
        connect(c, &QAction::triggered, this, [this, v, id = e.id] {
            v->convertToEncoding(id);
            updateTabTitle(v);
            updateStatusBar();
        });
    }
    menu->addSeparator();
    QAction *cur = menu->addAction(tr("Current: %1").arg(TextCodec::label(v->encoding())));
    cur->setEnabled(false);
}

void MainWindow::applyEditorSettingsToAll()
{
    for (Pane *p : allPanes())
        for (int i = 0; i < p->count(); ++i)
            if (auto *t = qobject_cast<TextEditorView *>(p->widget(i)))
                t->applyEditorSettings();
            else if (auto *h = qobject_cast<HexView *>(p->widget(i)))
                h->applyEditorSettings();
}

void MainWindow::zoomEditors(int delta)
{
    zoomArea(UiZoom::Center, delta);
}

// ---------------------------------------------------------------------
// Доступность: шрифт интерфейса, масштаб областей
// ---------------------------------------------------------------------

void MainWindow::applyAppearanceSettings()
{
    UiZoom::applyInterfaceFont();                   // диалоги, меню, подсказки
    setFont(UiZoom::interfaceFont());               // окно: с таблицей стилей шрифт приложения доходит не всегда
    applyTheme(QSettings().value("ui/theme", "system").toString());
    applyEditorSettingsToAll();
    for (int a : {UiZoom::Tree, UiZoom::Chat, UiZoom::Bottom, UiZoom::Center})
        applyAreaZoom(a);
}

int MainWindow::areaOf(const QWidget *w) const
{
    for (; w; w = w->parentWidget()) {
        if (w == m_treePanel)
            return UiZoom::Tree;
        if (w == m_rightPanel)
            return UiZoom::Chat;
        if (w == m_bottom)
            return UiZoom::Bottom;
        if (w == m_stack)
            return UiZoom::Center;
    }
    return -1;
}

int MainWindow::focusedArea() const
{
    const int a = areaOf(QApplication::focusWidget());
    return a >= 0 ? a : int(UiZoom::Center);
}

void MainWindow::applyAreaZoom(int area)
{
    const auto a = UiZoom::Area(area);
    const double k = UiZoom::factor(a);
    const QFont base = UiZoom::interfaceFont();
    switch (a) {
    case UiZoom::Tree:
        UiZoom::applyFontTree(m_treePanel, UiZoom::scaled(base, k));
        break;
    case UiZoom::Chat:
        UiZoom::applyFontTree(m_rightPanel, UiZoom::scaled(base, k));
        break;
    case UiZoom::Bottom:
        UiZoom::applyFontTree(m_bottom, UiZoom::scaled(base, k));
        break;
    case UiZoom::Center:
        // Текстовые вкладки масштабирует сам QScintilla (applyEditorSettings),
        // инструменты во вкладках (Git) — шрифт по масштабу редактора
        for (ToolView *tv : allTools())
            if (areaOf(tv) == UiZoom::Center)
                UiZoom::applyFontTree(tv, UiZoom::scaled(base, k));
        break;
    }
    for (ToolView *tv : allTools())
        if (areaOf(tv) == area)
            tv->applyZoom(k);
}

void MainWindow::zoomArea(int area, int delta)
{
    const auto a = UiZoom::Area(area);
    if (a == UiZoom::Center) {
        const int z = delta == 0 ? 0 : qBound(-8, TextEditorView::zoom() + delta, 30);
        TextEditorView::setZoom(z);
        applyEditorSettingsToAll();
    } else {
        const int p = UiZoom::percent(a);
        UiZoom::setPercent(a, delta == 0 ? 100 : p + delta * 10);
    }
    applyAreaZoom(area);
    flashStatus(tr("%1: %2%").arg(UiZoom::areaName(a)).arg(UiZoom::percent(a)), 2000);
}

void MainWindow::showAccessibilityDialog(bool firstRun)
{
    AccessibilityDialog::Hooks hooks;
    hooks.apply = [this] { applyAppearanceSettings(); };
    hooks.setLanguage = [this](const QString &code) { setLanguage(code); };
    AccessibilityDialog dlg(hooks, firstRun, this);
    dlg.exec();
    AccessibilityDialog::markFirstRunDone();
}

void MainWindow::showFirstRunSetupIfNeeded()
{
    if (!AccessibilityDialog::firstRunDone())
        showAccessibilityDialog(true);
    // Экскурсия — один раз; потом Help → Quick Tour
    if (!QSettings().value(QStringLiteral("ui/tourDone"), false).toBool())
        QTimer::singleShot(300, this, &MainWindow::startTour);
}

void MainWindow::startTour()
{
    if (findChild<TourOverlay *>())
        return; // уже идёт
    QWidget *corner = m_themeCombo ? m_themeCombo->parentWidget() : nullptr;
    const QList<TourOverlay::Step> steps = {
        {nullptr, tr("Welcome to Core Code"),
         tr("Core Code edits code where it lives: on a server over SSH/SFTP or FTP, or in a local folder. "
            "This short tour shows the main parts of the window. It takes a minute.")},
        {[this]() -> QWidget * { return m_connIndicator; }, tr("Connection"),
         tr("Open a connection with <b>File → Connections…</b>. This corner always shows its state: green when "
            "connected, a spinner while connecting, red if the connection is lost. Click it to reconnect or "
            "disconnect. Dropped connections come back by themselves.")},
        {[this]() -> QWidget * { return m_treePanel; }, tr("Files"),
         tr("The files of the connection. Double-click to open. <b>F2</b> renames, <b>Del</b> deletes, drag a file "
            "onto a folder to move it, drop files from your computer to upload them. Right-click for more.")},
        {[this]() -> QWidget * { return m_stack; }, tr("Tabs and panes"),
         tr("Open files appear here as tabs. Split the area into up to four panes with <b>Ctrl+\\</b>. "
            "<b>Ctrl+F</b> finds, <b>Ctrl+H</b> replaces, <b>Ctrl+Shift+F</b> searches all files. Files changed on "
            "the server reload by themselves.")},
        {[this]() -> QWidget * { return m_dock; }, tr("Workspaces"),
         tr("Each workspace keeps its own set of panes and tabs, e.g. one per task. <b>Ctrl+Shift+N</b> creates "
            "one; click a tile to switch. Everything is restored the next time you start Core Code.")},
        {[this]() -> QWidget * { return m_rightPanel; }, tr("Claude and Git"),
         tr("Ask Claude about the open code, let it edit files or run commands (it asks first). The <b>Git</b> tab "
            "shows changes and history: stage, commit, switch branches, pull and push, all on the server.")},
        {[this]() -> QWidget * { return menuBar(); }, tr("Tools"),
         tr("<b>Tools</b> opens terminals (local and SSH), Find in Files and Run Command in the bottom panel "
            "(<b>Ctrl+J</b>). <b>Ctrl</b> + mouse wheel zooms the part of the window under the pointer.")},
        {[corner]() -> QWidget * { return corner; }, tr("Theme and accessibility"),
         tr("Pick a theme here, including high contrast ones. <b>Aa</b> opens text size, editor font, panel sizes "
            "and cursor settings. You can run this tour again from <b>Help → Quick Tour</b>.")},
    };
    auto *tour = new TourOverlay(this, steps);
    connect(tour, &TourOverlay::finished, this, [](bool) { QSettings().setValue(QStringLiteral("ui/tourDone"), true); });
    tour->start();
}

void MainWindow::chooseEditorFont()
{
    bool ok = false;
    const QFont f = QFontDialog::getFont(&ok, TextEditorView::editorFont(), this, tr("Editor Font"),
                                         QFontDialog::MonospacedFonts);
    if (!ok)
        return;
    TextEditorView::setEditorFont(f);
    applyEditorSettingsToAll();
}

// ---------------------------------------------------------------------
// Операции с файлами в дереве
// ---------------------------------------------------------------------

static QString parentOf(const QString &path)
{
    const int i = path.lastIndexOf(QLatin1Char('/'));
    return i > 0 ? path.left(i) : QStringLiteral("/");
}

static QString joinPath(const QString &dir, const QString &name)
{
    return dir.endsWith(QLatin1Char('/')) ? dir + name : dir + QLatin1Char('/') + name;
}

void MainWindow::pathsRenamed(const QString &from, const QString &to)
{
    for (Pane *p : allPanes()) {
        for (int i = 0; i < p->count(); ++i) {
            auto *v = qobject_cast<DocumentView *>(p->widget(i));
            if (!v)
                continue;
            const QString dp = v->displayPath();
            if (dp == from)
                v->setDisplayPath(to);
            else if (dp.startsWith(from + QLatin1Char('/')))
                v->setDisplayPath(to + dp.mid(from.size()));
            else
                continue;
            updateTabTitle(v);
        }
    }
    updateStatusBar();
}

void MainWindow::renameSelected()
{
    bool isDir = false;
    const QString path = m_treePanel->selectedPath(&isDir);
    if (path.isEmpty() || path == m_remoteRoot || !ensureConnected())
        return;
    const QString oldName = QFileInfo(path).fileName();
    QInputDialog dlg(this);
    dlg.setWindowTitle(isDir ? tr("Rename Folder") : tr("Rename File"));
    dlg.setLabelText(tr("New name:"));
    dlg.setTextValue(oldName);
    dlg.resize(420, dlg.sizeHint().height());
    // Выделяем имя без расширения, как в проводнике
    QTimer::singleShot(0, &dlg, [&dlg, oldName, isDir] {
        if (auto *le = dlg.findChild<QLineEdit *>()) {
            const int dot = oldName.lastIndexOf(QLatin1Char('.'));
            le->setSelection(0, (!isDir && dot > 0) ? dot : int(oldName.size()));
        }
    });
    if (dlg.exec() != QDialog::Accepted)
        return;
    const QString newName = dlg.textValue().trimmed();
    if (newName.isEmpty() || newName == oldName)
        return;
    if (newName.contains(QLatin1Char('/')) || newName.contains(QLatin1Char('\\'))) {
        QMessageBox::warning(this, tr("Rename"), tr("The name cannot contain / or \\."));
        return;
    }
    const QString to = joinPath(parentOf(path), newName);
    if (!withReconnect([&] { return m_backend->rename(path, to); })) {
        if (m_backend && m_backend->isConnected())
            QMessageBox::warning(this, tr("Rename"), m_backend->lastError());
        return;
    }
    pathsRenamed(path, to);
    m_treePanel->refresh();
}

void MainWindow::moveItem(const QString &from, const QString &targetDir)
{
    if (from.isEmpty() || targetDir.isEmpty() || parentOf(from) == targetDir || from == targetDir
        || targetDir.startsWith(from + QLatin1Char('/')) || !ensureConnected())
        return;
    const QString to = joinPath(targetDir, QFileInfo(from).fileName());
    if (QMessageBox::question(this, tr("Move"), tr("Move \u201c%1\u201d to\n%2?").arg(QFileInfo(from).fileName(), targetDir))
        != QMessageBox::Yes)
        return;
    if (!withReconnect([&] { return m_backend->rename(from, to); })) {
        if (m_backend && m_backend->isConnected())
            QMessageBox::warning(this, tr("Move"), m_backend->lastError());
        return;
    }
    pathsRenamed(from, to);
    m_treePanel->refresh();
}

void MainWindow::uploadDialog(bool folder, const QString &targetDir)
{
    const QString start = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    QStringList paths;
    if (folder) {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Upload Folder"), start);
        if (!d.isEmpty())
            paths << d;
    } else {
        paths = QFileDialog::getOpenFileNames(this, tr("Upload Files"), start);
    }
    if (!paths.isEmpty())
        uploadLocal(paths, targetDir);
}

void MainWindow::uploadLocal(const QStringList &localPaths, const QString &targetDir)
{
    if (localPaths.isEmpty() || !ensureConnected())
        return;

    struct Item { QString local, remote; bool dir; qint64 size; };
    QVector<Item> dirs, files;
    qint64 total = 0;
    for (const QString &p : localPaths) {
        const QFileInfo fi(p);
        const QString base = joinPath(targetDir, fi.fileName());
        if (fi.isDir()) {
            dirs.append({p, base, true, 0});
            QDirIterator it(p, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString lp = it.next();
                const QFileInfo f = it.fileInfo();
                const QString remote = joinPath(base, QDir(p).relativeFilePath(lp));
                if (f.isDir())
                    dirs.append({lp, remote, true, 0});
                else if (f.isFile()) {
                    files.append({lp, remote, false, f.size()});
                    total += f.size();
                }
            }
        } else if (fi.isFile()) {
            files.append({p, base, false, fi.size()});
            total += fi.size();
        }
    }
    // Что уже есть в целевой папке — спросим один раз
    QVector<FileEntry> existing;
    m_backend->listDir(targetDir, existing);
    QStringList clashes;
    for (const QString &p : localPaths)
        for (const FileEntry &e : existing)
            if (e.name == QFileInfo(p).fileName())
                clashes << e.name;
    if (!clashes.isEmpty()) {
        const auto btn = QMessageBox::question(this, tr("Upload"),
            tr("Already in %1:\n%2\n\nReplace?").arg(targetDir, clashes.mid(0, 10).join(QLatin1Char('\n'))),
            QMessageBox::Yes | QMessageBox::Cancel);
        if (btn != QMessageBox::Yes)
            return;
    }
    // Родительские папки раньше вложенных
    std::sort(dirs.begin(), dirs.end(), [](const Item &a, const Item &b) { return a.remote.size() < b.remote.size(); });

    QProgressDialog progress(tr("Uploading\u2026"), tr("Cancel"), 0, 1000, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    QStringList errors;
    for (const Item &d : std::as_const(dirs))
        m_backend->createDir(d.remote); // уже существует — не ошибка
    qint64 doneBytes = 0;
    int n = 0;
    for (const Item &f : std::as_const(files)) {
        if (progress.wasCanceled())
            break;
        progress.setLabelText(tr("Uploading %1 (%2 of %3)").arg(QFileInfo(f.local).fileName()).arg(++n).arg(files.size()));
        const qint64 before = doneBytes;
        const bool ok = withReconnect([&] {
            return m_backend->uploadFile(f.local, f.remote,
                [&](qint64 done) {
                    progress.setValue(total > 0 ? int((before + done) * 1000 / total) : 0);
                    QApplication::processEvents();
                },
                [&] { return progress.wasCanceled(); });
        });
        if (!ok && !progress.wasCanceled())
            errors << QStringLiteral("%1: %2").arg(f.remote, m_backend ? m_backend->lastError() : QString());
        doneBytes = before + f.size;
        progress.setValue(total > 0 ? int(doneBytes * 1000 / total) : 1000);
        if (m_backend && !m_backend->isConnected())
            break;
    }
    progress.reset();
    m_treePanel->refresh();
    m_treePanel->expandPaths({targetDir});
    if (!errors.isEmpty())
        QMessageBox::warning(this, tr("Upload"), tr("Not uploaded:\n%1").arg(errors.mid(0, 15).join(QLatin1Char('\n'))));
    else if (!progress.wasCanceled())
        flashStatus(tr("Uploaded %n file(s) to %1", nullptr, int(files.size())).arg(targetDir), 5000);
}

void MainWindow::downloadRemote(const QString &remotePath, bool isDir)
{
    if (!ensureConnected())
        return;
    const QString dest = QFileDialog::getExistingDirectory(this, tr("Download to"),
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    if (dest.isEmpty())
        return;

    struct Item { QString remote, local; qint64 size; };
    QVector<Item> files;
    QStringList dirs;
    const QString name = QFileInfo(remotePath).fileName();
    if (isDir) {
        // Обход папки на сервере
        QStringList queue{remotePath};
        while (!queue.isEmpty()) {
            const QString dir = queue.takeFirst();
            const QString localDir = QDir(dest).filePath(name + dir.mid(remotePath.size()));
            dirs << localDir;
            QVector<FileEntry> entries;
            if (!withReconnect([&] { return m_backend->listDir(dir, entries); })) {
                QMessageBox::warning(this, tr("Download"), m_backend ? m_backend->lastError() : QString());
                return;
            }
            for (const FileEntry &e : entries) {
                const QString rp = joinPath(dir, e.name);
                if (e.isDir)
                    queue << rp;
                else
                    files.append({rp, QDir(localDir).filePath(e.name), e.size});
            }
        }
    } else {
        files.append({remotePath, QDir(dest).filePath(name), -1});
    }
    for (const QString &d : std::as_const(dirs))
        QDir().mkpath(d);

    QProgressDialog progress(tr("Downloading\u2026"), tr("Cancel"), 0, int(files.size()), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    QStringList errors;
    for (int i = 0; i < files.size(); ++i) {
        if (progress.wasCanceled())
            break;
        const Item &f = files[i];
        progress.setLabelText(tr("Downloading %1 (%2 of %3)").arg(QFileInfo(f.remote).fileName()).arg(i + 1).arg(files.size()));
        progress.setValue(i);
        const bool ok = withReconnect([&] {
            return m_backend->downloadFile(f.remote, f.local, [&](qint64) { QApplication::processEvents(); },
                                           [&] { return progress.wasCanceled(); });
        });
        if (!ok && !progress.wasCanceled())
            errors << QStringLiteral("%1: %2").arg(f.remote, m_backend ? m_backend->lastError() : QString());
        if (m_backend && !m_backend->isConnected())
            break;
    }
    progress.setValue(int(files.size()));
    if (!errors.isEmpty())
        QMessageBox::warning(this, tr("Download"), tr("Not downloaded:\n%1").arg(errors.mid(0, 15).join(QLatin1Char('\n'))));
    else if (!progress.wasCanceled())
        flashStatus(tr("Downloaded to %1").arg(QDir::toNativeSeparators(dest)), 6000);
}

// ---------------------------------------------------------------------
// Сохранить всё, выход, сессия
// ---------------------------------------------------------------------

bool MainWindow::saveAll()
{
    QStringList failed;
    int saved = 0;
    for (Pane *p : allPanes()) {
        for (int i = 0; i < p->count(); ++i) {
            auto *v = qobject_cast<DocumentView *>(p->widget(i));
            if (!v || !v->isDirty() || !v->canSave())
                continue;
            if (v->displayPath().isEmpty()) {
                failed << p->tabText(i);
                continue;
            }
            if (saveView(v)) {
                ++saved;
            } else {
                failed << v->displayPath();
            }
        }
    }
    updateStatusBar();
    if (!failed.isEmpty()) {
        QMessageBox::warning(this, tr("Save All"), tr("Not saved:\n%1").arg(failed.join(QLatin1Char('\n'))));
        return false;
    }
    if (saved)
        flashStatus(tr("Saved %n file(s)", nullptr, saved), 3000);
    return true;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    QStringList dirty;
    for (Pane *p : allPanes())
        for (int i = 0; i < p->count(); ++i)
            if (auto *v = qobject_cast<DocumentView *>(p->widget(i)); v && v->isDirty())
                dirty << (v->displayPath().isEmpty() ? p->tabText(i) : v->displayPath());
    if (!dirty.isEmpty()) {
        QMessageBox box(QMessageBox::Warning, tr("Unsaved Changes"),
                        tr("These files have unsaved changes:\n%1\n\nSave them before closing?")
                            .arg(dirty.mid(0, 12).join(QLatin1Char('\n'))),
                        QMessageBox::SaveAll | QMessageBox::Discard | QMessageBox::Cancel, this);
        box.setDefaultButton(QMessageBox::SaveAll);
        const int r = box.exec();
        if (r == QMessageBox::Cancel || (r == QMessageBox::SaveAll && !saveAll())) {
            event->ignore();
            return;
        }
    }
    saveSession();
    m_sessionSaved = true;
    event->accept();
}

void MainWindow::saveSession()
{
    if (m_sessionSaved)
        return;
    QSettings s;
    s.setValue("ui/geometry", saveGeometry());

    QJsonObject root;
    // Подключение: сохранённый профиль — по id (пароль в хранилище), локальная папка — по пути
    if (!m_currentProfile.type.isEmpty()) {
        QJsonObject conn;
        conn["type"] = m_currentProfile.type;
        conn["id"] = m_currentProfile.id;
        conn["root"] = m_remoteRoot;
        conn["name"] = m_connectionDisplayName;
        conn["expanded"] = QJsonArray::fromStringList(m_treePanel->expandedPaths());
        root["connection"] = conn;
    }
    QJsonArray wsArr;
    for (Workspace *ws : std::as_const(m_workspaces)) {
        QJsonObject w;
        w["name"] = ws->name;
        w["color"] = ws->color.name();
        w["activePane"] = int(ws->panes().indexOf(ws->activePane()));
        QJsonArray panes;
        for (Pane *p : ws->panes()) {
            QJsonObject po;
            QJsonArray tabs;
            int current = -1;
            for (int i = 0; i < p->count(); ++i) {
                QJsonObject t;
                if (auto *tool = qobject_cast<ToolView *>(p->widget(i))) {
                    t["tool"] = tool->toolId();
                } else if (auto *v = qobject_cast<DocumentView *>(p->widget(i))) {
                    if (v->displayPath().isEmpty())
                        continue; // новый несохранённый файл
                    t["path"] = v->displayPath();
                    if (qobject_cast<HexView *>(v))
                        t["hex"] = true;
                    if (auto *tv = qobject_cast<TextEditorView *>(v)) {
                        t["line"] = tv->currentLine();
                        t["encoding"] = tv->encoding();
                    }
                } else {
                    continue;
                }
                if (i == p->currentIndex())
                    current = int(tabs.size());
                tabs.append(t);
            }
            po["tabs"] = tabs;
            po["current"] = current;
            panes.append(po);
        }
        w["panes"] = panes;
        wsArr.append(w);
    }
    root["workspaces"] = wsArr;
    root["activeWorkspace"] = int(m_workspaces.indexOf(m_ws));
    s.setValue("session/state", QJsonDocument(root).toJson(QJsonDocument::Compact));
}

void MainWindow::restoreSession()
{
    QSettings s;
    if (!s.value("session/restore", true).toBool())
        return;
    const QJsonObject root = QJsonDocument::fromJson(s.value("session/state").toByteArray()).object();
    if (root.isEmpty())
        return;

    // Области и панели — сразу, даже если подключиться не выйдет: раскладка останется прежней
    const QJsonArray wsArr = root["workspaces"].toArray();
    while (m_workspaces.size() < wsArr.size())
        if (!newWorkspace())
            break;
    for (int i = 0; i < wsArr.size() && i < m_workspaces.size(); ++i) {
        const QJsonObject w = wsArr.at(i).toObject();
        Workspace *ws = m_workspaces.at(i);
        if (!w["name"].toString().isEmpty())
            ws->name = w["name"].toString();
        if (QColor c(w["color"].toString()); c.isValid())
            ws->color = c;
        const int paneCount = qBound(1, int(w["panes"].toArray().size()), Workspace::kMaxPanes);
        while (ws->panes().size() < paneCount && ws->addPane()) {}
    }
    refreshDock();

    // Подключение
    const QJsonObject conn = root["connection"].toObject();
    const QString type = conn["type"].toString();
    bool connected = false;
    if (!type.isEmpty()) {
        ConnectionProfile profile;
        bool found = false;
        if (type == QLatin1String("local") && conn["id"].toString().isEmpty()) {
            profile.type = type;
            profile.name = conn["name"].toString();
            profile.remoteDir = conn["root"].toString();
            found = QFileInfo(profile.remoteDir).isDir();
        } else {
            for (const ConnectionProfile &p : ConnectionStore::loadAll())
                if (p.id == conn["id"].toString()) {
                    profile = p;
                    found = true;
                }
        }
        if (found) {
            // Как при обрыве: окно прогресса, повтор при ошибке, отмена
            m_currentProfile = profile;
            m_remoteRoot = conn["root"].toString();
            m_connectionDisplayName = conn["name"].toString();
            m_treePanel->clear();
            updateWindowTitle();
            QProgressDialog progress(tr("Connecting to \u201c%1\u201d\u2026").arg(m_connectionDisplayName),
                                     tr("Cancel"), 0, 0, this);
            progress.setWindowTitle(tr("Restoring Session"));
            progress.setWindowModality(Qt::WindowModal);
            progress.setMinimumDuration(400);
            const QString baseLabel = progress.labelText();
            connect(this, &MainWindow::connectStage, &progress, [&progress, baseLabel](const QString &t) {
                progress.setLabelText(baseLabel + QStringLiteral("\n") + t);
            });
            bool ok = false;
            QEventLoop loop;
            connect(this, &MainWindow::reconnectFinished, &loop, [&](bool r) { ok = r; loop.quit(); });
            connect(&progress, &QProgressDialog::canceled, &loop, [&] { cancelReconnect(); loop.quit(); });
            startReconnect();
            if (m_reconnecting)
                loop.exec();
            progress.reset();
            connected = ok || (m_backend && m_backend->isConnected());
            if (connected) {
                QStringList exp;
                for (const QJsonValue &v : conn["expanded"].toArray())
                    exp << v.toString();
                m_treePanel->expandPaths(exp);
            } else {
                            if (!progress.wasCanceled() && !m_reconnectError.isEmpty())
                    QMessageBox::warning(this, tr("Restoring Session"),
                                         tr("Cannot connect to \u201c%1\u201d:\n%2").arg(m_connectionDisplayName, m_reconnectError));
                delete m_backend;
                m_backend = nullptr;
                m_currentProfile = ConnectionProfile();
                m_currentProfile.type.clear();
                m_connectionDisplayName.clear();
                m_treePanel->clear();
                setConnectedState(false);
                updateWindowTitle();
            }
        }
    }

    // Вкладки
    QStringList missing;
    for (int i = 0; i < wsArr.size() && i < m_workspaces.size(); ++i) {
        Workspace *ws = m_workspaces.at(i);
        switchToWorkspace(ws);
        const QJsonArray panes = wsArr.at(i).toObject()["panes"].toArray();
        for (int pi = 0; pi < panes.size() && pi < ws->panes().size(); ++pi) {
            Pane *pane = ws->panes().at(pi);
            ws->setActivePane(pane);
            const QJsonObject po = panes.at(pi).toObject();
            QWidget *currentWidget = nullptr;
            const QJsonArray tabs = po["tabs"].toArray();
            for (int ti = 0; ti < tabs.size(); ++ti) {
                const QJsonObject t = tabs.at(ti).toObject();
                QWidget *opened = nullptr;
                if (t.contains("tool")) {
                    const ToolInfo *info = ToolRegistry::instance().find(t["tool"].toString());
                    if (info && info->placement == ToolInfo::Tab) {
                        openTool(info->id);
                        opened = pane->currentWidget();
                    }
                } else if (connected) {
                    const QString path = t["path"].toString();
                    if (t["hex"].toBool())
                        openFileAsHex(path, -1);
                    else
                        openFile(path, -1);
                    DocumentView *v = findOpenView(path);
                    if (!v) {
                        missing << path;
                        continue;
                    }
                    if (auto *tv = qobject_cast<TextEditorView *>(v)) {
                        if (t.contains("encoding") && t["encoding"].toString() != tv->encoding())
                            tv->reopenWithEncoding(t["encoding"].toString());
                        if (t["line"].toInt() > 1)
                            tv->goToLine(t["line"].toInt());
                    }
                    opened = v;
                }
                if (ti == po["current"].toInt())
                    currentWidget = opened;
            }
            if (currentWidget)
                pane->setCurrentWidget(currentWidget);
        }
        const int ap = wsArr.at(i).toObject()["activePane"].toInt();
        if (ap >= 0 && ap < ws->panes().size())
            ws->setActivePane(ws->panes().at(ap));
    }
    const int active = root["activeWorkspace"].toInt();
    if (active >= 0 && active < m_workspaces.size())
        switchToWorkspace(m_workspaces.at(active));
    refreshDock();
    updateStatusBar();
    if (!missing.isEmpty())
        flashStatus(tr("Not reopened: %1").arg(missing.join(QStringLiteral(", "))), 8000);
}

void MainWindow::showRightPanel(const QString &pageId)
{
    if (m_rightPanel->isHidden()) {
        m_rightPanel->show();
        if (m_actChat) {
            QSignalBlocker block(m_actChat);
            m_actChat->setChecked(true);
        }
        QSettings().setValue("ui/chatVisible", true);
    }
    m_rightPanel->setCurrent(pageId);
    if (QWidget *p = m_rightPanel->page(pageId); p && pageId != QLatin1String("chat"))
        p->setFocus();
}

// ---------------------------------------------------------------------
// Изменения открытых файлов на сервере
// ---------------------------------------------------------------------

static bool isFileView(DocumentView *v)
{
    return v && !qobject_cast<ToolView *>(v) && !v->displayPath().isEmpty();
}

void MainWindow::watchView(DocumentView *view)
{
    if (auto *tev = qobject_cast<TextEditorView *>(view)) {
        connect(tev, &TextEditorView::externalReloadRequested, this, [this, tev] {
            if (tev->isDirty() && QMessageBox::question(this, tr("Reload"),
                    tr("Your unsaved changes in \u201c%1\u201d will be lost. Reload it from the server?")
                        .arg(QFileInfo(tev->displayPath()).fileName())) != QMessageBox::Yes)
                return;
            reloadView(tev);
        });
        connect(tev, &TextEditorView::externalCompareRequested, this, [this, tev] { compareWithServer(tev, true); });
        connect(tev, &TextEditorView::externalKeepRequested, this, [this, tev] {
            // Своя версия главнее: сохранение больше не будет предупреждать об этой версии сервера
            tev->setRemoteStamp(tev->notifiedStamp());
            tev->hideExternalChange();
        });
        connect(tev, &TextEditorView::externalSaveRequested, this, [this, tev] {
            tev->setRemoteStamp(RemoteStat()); // файла нет — просто создать заново
            if (saveView(tev))
                m_treePanel->refresh();
        });
        connect(tev, &TextEditorView::externalCloseRequested, this, [this, tev] {
            for (Pane *p : allPanes())
                if (const int i = p->indexOf(tev); i >= 0) {
                    closeTab(p, i);
                    return;
                }
        });
    }
    stampView(view);
}

void MainWindow::stampView(DocumentView *view)
{
    auto *proxy = dynamic_cast<BackendProxy *>(m_backend);
    if (!proxy || !isFileView(view))
        return;
    QPointer<DocumentView> v(view);
    const QString path = view->displayPath();
    proxy->statAsync(path, [v, path](const RemoteStat &st) {
        if (v && v->displayPath() == path && st.ok)
            v->setRemoteStamp(st);
    });
}

void MainWindow::checkView(DocumentView *view)
{
    auto *proxy = dynamic_cast<BackendProxy *>(m_backend);
    if (!proxy || !isFileView(view) || m_reconnecting || !proxy->isConnected())
        return;
    if (!view->remoteStamp().ok) { // отметки ещё нет (не успели или файл новый) — просто взять её
        stampView(view);
        return;
    }
    QPointer<DocumentView> v(view);
    const QString path = view->displayPath();
    proxy->statAsync(path, [this, v, path](const RemoteStat &st) {
        if (v && v->displayPath() == path)
            onRemoteStat(v, st);
    });
}

void MainWindow::checkVisibleViews()
{
    if (!isActiveWindow() || QApplication::activeModalWidget())
        return; // окно в фоне — проверим, когда вернутся (applicationStateChanged)
    if (auto *proxy = dynamic_cast<BackendProxy *>(m_backend); !proxy || proxy->busy())
        return;
    for (Pane *p : allPanes())
        if (auto *v = qobject_cast<DocumentView *>(p->currentWidget()); v && p->isVisible())
            checkView(v);
}

void MainWindow::checkAllViews()
{
    int n = 0;
    for (Pane *p : allPanes())
        for (int i = 0; i < p->count() && n < 100; ++i)
            if (auto *v = qobject_cast<DocumentView *>(p->widget(i)); isFileView(v)) {
                checkView(v);
                ++n;
            }
}

void MainWindow::onRemoteStat(DocumentView *view, const RemoteStat &st)
{
    auto *tev = qobject_cast<TextEditorView *>(view);
    if (!st.ok) {
        // Удалён или переименован — сказать один раз (ошибку связи не считаем)
        if (st.notFound && tev && !view->notifiedStamp().notFound) {
            RemoteStat gone;
            gone.notFound = true;
            view->setNotifiedStamp(gone);
            tev->showExternalChange(TextEditorView::ExternalChange::Deleted);
        }
        return;
    }
    if (st.sameAs(view->remoteStamp()) || st.sameAs(view->notifiedStamp()))
        return; // не менялся или уже сообщили
    const QString name = QFileInfo(view->displayPath()).fileName();
    const bool autoReload = QSettings().value(QStringLiteral("editor/autoReload"), true).toBool();
    if (!view->isDirty() && autoReload) {
        reloadView(view);
        flashStatus(tr("\u201c%1\u201d changed on the server \u2014 reloaded").arg(name), 5000);
        return;
    }
    view->setNotifiedStamp(st);
    if (tev)
        tev->showExternalChange(TextEditorView::ExternalChange::Modified);
    else
        reloadView(view); // картинка, hex — своих правок там нет
}

void MainWindow::reloadView(DocumentView *view)
{
    if (!withReconnect([&] { return view->reloadFromBackend(m_backend); }))
        return;
    stampView(view);
    updateTabTitle(view);
    updateStatusBar();
}

int MainWindow::compareWithServer(TextEditorView *view, bool offerChoices)
{
    // Версия с сервера — во временный файл, в той же кодировке, что и вкладка
    QTemporaryDir tmp;
    const QString local = tmp.filePath(QStringLiteral("server-copy"));
    RemoteStat st;
    if (!withReconnect([&] {
            st = m_backend->stat(view->displayPath());
            return m_backend->downloadFile(view->displayPath(), local);
        })) {
        if (m_backend && m_backend->isConnected() && !userCancelled())
            QMessageBox::warning(this, tr("Compare"), m_backend->lastError());
        return DiffDialog::Close;
    }
    QFile f(local);
    QByteArray bytes;
    if (f.open(QIODevice::ReadOnly))
        bytes = f.readAll();
    bytes.remove(0, TextCodec::bomLength(bytes, view->encoding()));
    TextCodec::Decoder dec(view->encoding());
    const QString serverText = dec.decode(bytes);
    const QString name = QFileInfo(view->displayPath()).fileName();
    const QString diff = TextDiff::unified(serverText, view->editorText(), tr("%1 (server)").arg(name),
                                           tr("%1 (yours)").arg(name));
    DiffDialog dlg(tr("Compare \u201c%1\u201d with the server").arg(name), diff, offerChoices, this);
    dlg.exec();
    if (dlg.choice() == DiffDialog::UseServer) {
        reloadView(view);
    } else if (dlg.choice() == DiffDialog::KeepMine) {
        if (st.ok)
            view->setRemoteStamp(st); // сохранение заменит версию сервера без вопросов
        view->hideExternalChange();
    }
    return dlg.choice();
}

bool MainWindow::confirmOverwrite(DocumentView *view)
{
    // Сохраняем поверх версии, которую видели при открытии? Иначе — спросить
    if (!view->remoteStamp().ok || !m_backend)
        return true;
    const RemoteStat st = m_backend->stat(view->displayPath());
    if (!st.ok || st.sameAs(view->remoteStamp()))
        return true; // не изменился (или удалён — тогда просто создаём заново)
    auto *tev = qobject_cast<TextEditorView *>(view);
    const QString name = QFileInfo(view->displayPath()).fileName();
    for (;;) {
        QMessageBox box(QMessageBox::Warning, tr("File Changed on Server"),
                        tr("\u201c%1\u201d was changed on the server after you opened it.\n\n"
                           "Saving will replace those changes with your version.").arg(name),
                        QMessageBox::NoButton, this);
        QPushButton *overwrite = box.addButton(tr("Overwrite"), QMessageBox::DestructiveRole);
        QPushButton *compare = tev ? box.addButton(tr("Compare\u2026"), QMessageBox::ActionRole) : nullptr;
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(compare ? compare : overwrite);
        box.exec();
        if (box.clickedButton() == static_cast<QAbstractButton *>(overwrite))
            return true;
        if (compare && box.clickedButton() == static_cast<QAbstractButton *>(compare)) {
            const int c = compareWithServer(tev, true);
            if (c == DiffDialog::KeepMine)
                return true;
            if (c == DiffDialog::UseServer)
                return false; // перечитали с сервера — сохранять нечего
            continue; // закрыли сравнение — спросить снова
        }
        return false;
    }
}

void MainWindow::flashStatus(const QString &text, int ms)
{
    m_flashLabel->setText(text);
    m_flashLabel->show();
    m_flashTimer->start(ms > 0 ? ms : 4000);
}

void MainWindow::workingTreeChanged()
{
    if (m_backend && m_backend->isConnected())
        m_treePanel->refresh();
    checkAllViews(); // вкладки без правок перечитаются, с правками — покажут полосу
}
