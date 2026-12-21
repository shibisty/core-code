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

    m_darkTheme = settings.value("ui/darkTheme", false).toBool();
    applyTheme(m_darkTheme);

    AiTools::setHost(this); // инструменты чата видят этот редактор
    McpManager::instance()->reload(); // MCP-серверы для чата запускаются в фоне
    if (McpServer::enabled())
        McpServer::instance()->start(); // наш MCP-сервер для Claude Code, Cursor…

    resize(1200, 750);
    updateWindowTitle();
}

MainWindow::~MainWindow()
{
    QSettings s;
    if (!m_chatPanel->isHidden())
        s.setValue("ui/mainSplitter", m_splitter->saveState()); // скрытая панель дала бы нулевую ширину
    s.setValue("ui/chatVisible", !m_chatPanel->isHidden());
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
    connect(m_treePanel, &FileTreePanel::backendDisconnected, this, &MainWindow::onTreeBackendDisconnected);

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

    // Правый сайдбар под чат с LLM (пока пустая выделенная область).
    m_chatPanel = new ChatPanel(this);
    connect(m_chatPanel, &ChatPanel::openPathRequested, this, &MainWindow::openPathFromChat);

    m_splitter = new QSplitter(this);
    m_splitter->addWidget(m_treePanel);
    m_splitter->addWidget(m_centerSplit);
    m_splitter->addWidget(m_chatPanel);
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
        m_chatPanel->setVisible(st.value("ui/chatVisible", true).toBool());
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
    statusBar()->addWidget(m_statusLenLines, 1);
    statusBar()->addWidget(m_statusLnCol, 1);
    statusBar()->addPermanentWidget(m_statusCharsetEol);

    // Переключатель темы — иконкой в правом углу строки меню, а не пунктом
    // меню/тулбара. Создаётся один раз (buildUi вызывается только в
    // конструкторе) и переживает retranslateUi(), т.к. corner widget не
    // трогается menuBar()->clear().
    m_themeButton = new QToolButton(this);
    m_themeButton->setAutoRaise(true);
    m_themeButton->setCursor(Qt::PointingHandCursor);
    connect(m_themeButton, &QToolButton::clicked, this, &MainWindow::onToggleTheme);
    menuBar()->setCornerWidget(m_themeButton, Qt::TopRightCorner);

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
    fileMenu->addSeparator();

    auto *importMenu = fileMenu->addMenu(tr("Import"));
    importMenu->addAction(tr("Import from FileZilla..."), this, &MainWindow::onImportFileZilla);
    importMenu->addAction(tr("Import from PuTTY"), this, &MainWindow::onImportPutty);

    auto *exportMenu = fileMenu->addMenu(tr("Export"));
    exportMenu->addAction(tr("Export to FileZilla..."), this, &MainWindow::onExportFileZilla);
    exportMenu->addAction(tr("Export to PuTTY"), this, &MainWindow::onExportPutty);

    auto *editMenu = menuBar()->addMenu(tr("Edit"));
    m_actNewFile = editMenu->addAction(tr("New File"), this, &MainWindow::onNewFile);
    m_actNewFolder = editMenu->addAction(tr("New Folder"), this, &MainWindow::onNewFolder);
    m_actDelete = editMenu->addAction(tr("Delete"), this, &MainWindow::onDeleteSelected);
    editMenu->addSeparator();
    m_actRefresh = editMenu->addAction(tr("Refresh Tree"), this, &MainWindow::onRefresh);

    menuBar()->addMenu(tr("Search"));
    auto *viewMenu = menuBar()->addMenu(tr("View"));
    m_actChat = viewMenu->addAction(tr("Chat Panel"));
    m_actChat->setCheckable(true);
    m_actChat->setChecked(!m_chatPanel->isHidden());
    m_actChat->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")));
    connect(m_actChat, &QAction::toggled, this, [this](bool on) {
        m_chatPanel->setVisible(on);
        if (on)
            m_chatPanel->focusInput();
        QSettings().setValue("ui/chatVisible", on);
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
    menuBar()->addMenu(tr("Encoding"));

    auto *toolsMenu = menuBar()->addMenu(tr("Tools"));
    for (const ToolInfo &ti : ToolRegistry::instance().all()) {
        QAction *a = toolsMenu->addAction(ti.title());
        if (!ti.shortcut.isEmpty())
            a->setShortcut(QKeySequence(ti.shortcut));
        const QString id = ti.id;
        connect(a, &QAction::triggered, this, [this, id] { openTool(id); });
    }

    buildLanguageMenu(menuBar());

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

    updateThemeButtonAppearance(); // тултип зависит от языка — обновляем при каждой пересборке меню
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
        auto *item = new QListWidgetItem(lang.first, listWidget);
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
        QSettings settings;
        settings.setValue("ui/language", code);

        bool loaded = installTranslatorForLanguage(code);
        languageMenu->close();
        retranslateUi();

        if (!loaded) {
            QMessageBox::information(this, tr("Language"),
                tr("No translation file found for \"%1\" yet (translations/ssheditor_%2.qm) — "
                   "staying in English.").arg(item->text(), code));
        }
    });
}

void MainWindow::setConnectedState(bool connected)
{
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

    auto btn = QMessageBox::question(this, tr("Connection Lost"),
        tr("The connection to \"%1\" was lost. Reconnect?").arg(m_connectionDisplayName));
    if (btn != QMessageBox::Yes)
        return false;

    if (m_backend) {
        delete m_backend; // старое соединение уже мертво, просто освобождаем объект
        m_backend = nullptr;
    }

    QString error;
    FileBackend *backend = BackendRegistry::instance().createAndConnect(m_currentProfile, &error);
    if (!backend) {
        QMessageBox::critical(this, tr("Reconnect Failed"), error);
        setConnectedState(false);
        return false;
    }

    m_backend = backend;
    resetToolConnection();
    m_treePanel->setBackend(m_backend, m_remoteRoot);
    setConnectedState(true);
    updateWindowTitle();
    return true;
}

void MainWindow::onTreeBackendDisconnected()
{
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
    if (mgr.exec() != QDialog::Accepted)
        return;

    FileBackend *newBackend = mgr.takeBackend();

    if (!closeAllTabs()) {
        newBackend->disconnectBackend();
        delete newBackend;
        return;
    }

    if (m_backend) {
        m_backend->disconnectBackend();
        delete m_backend;
    }
    m_backend = newBackend;
    m_remoteRoot = mgr.rootPath();
    m_currentProfile = mgr.resultProfile(); // запоминаем для реконнекта, если соединение потом оборвётся
    resetToolConnection();
    m_treePanel->setBackend(m_backend, m_remoteRoot);

    setConnectedState(true);
    m_connectionDisplayName = mgr.displayName();
    updateWindowTitle();
    updateStatusBar();
}

void MainWindow::onDisconnect()
{
    if (!closeAllTabs())
        return;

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

    m_backend = backend;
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
    menu.addAction(tr("New File"), this, &MainWindow::onNewFile);
    menu.addAction(tr("New Folder"), this, &MainWindow::onNewFolder);
    menu.addSeparator();
    menu.addAction(tr("Delete"), this, &MainWindow::onDeleteSelected);
    if (!isDir && !path.isEmpty()) {
        menu.addAction(tr("Open as Hex"), this, [this, path]() {
            openFileAsHex(path, -1);
        });
    }
    menu.addSeparator();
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

    if (!view->loadFromBackend(m_backend, path, sizeHint)) {
        delete view;
        return;
    }

    connect(view, &DocumentView::statusChanged, this, &MainWindow::updateStatusBar);
    connect(view, &DocumentView::dirtyChanged, this, [this, view](bool) { updateTabTitle(view); });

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
    if (!m_backend->createEmptyFile(fullPath)) {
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
    if (!m_backend->createDir(fullPath)) {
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

    bool ok = isDir ? m_backend->removeDirRecursive(path) : m_backend->removeFile(path);
    if (!ok) {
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

    if (!ensureConnected())
        return;

    if (view->saveToBackend(m_backend, view->displayPath())) {
        updateTabTitle(view);
        updateStatusBar();
        statusBar()->showMessage(tr("Saved: %1").arg(view->displayPath()), 3000);
    }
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
        updateTabTitle(view);
        updateStatusBar();
        m_treePanel->refresh();
        statusBar()->showMessage(tr("Saved: %1").arg(name), 3000);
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
    if (m_translator) {
        QApplication::removeTranslator(m_translator);
        delete m_translator;
        m_translator = nullptr;
    }

    if (code == "en")
        return true; // английский — исходный язык, переводчик не нужен

    auto *t = new QTranslator(this);
    const QString qmPath = QApplication::applicationDirPath() + "/translations/ssheditor_" + code + ".qm";
    if (t->load(qmPath) || t->load(":/translations/ssheditor_" + code + ".qm")) {
        QApplication::installTranslator(t);
        m_translator = t;
        return true;
    }
    delete t;
    return false; // .qm не найден — молча остаёмся на английском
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

void MainWindow::onToggleTheme()
{
    m_darkTheme = !m_darkTheme;
    applyTheme(m_darkTheme);
    QSettings settings;
    settings.setValue("ui/darkTheme", m_darkTheme);
}

void MainWindow::applyTheme(bool dark)
{
    m_darkTheme = dark;
    m_currentTheme = ThemeManager::load(dark);
    const Theme &t = m_currentTheme;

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
        QLineEdit, QSpinBox, QComboBox { background-color: %4; color: %2; border: 1px solid %7; }
        QPlainTextEdit { background-color: %1; color: %2; }
        QSplitter::handle:horizontal { background-color: %7; width: 4px; }
        QSplitter::handle:horizontal:hover { background-color: %3; }
        QSplitter::handle:vertical { background-color: %7; height: 4px; }
        QSplitter::handle:vertical:hover { background-color: %3; }
        #workspaceDock { background-color: %4; border-top: 1px solid %7; }
        #workspaceDock QToolButton { background-color: transparent; border: none; font-size: 16px; }
        #workspaceDock QToolButton:hover { background-color: %3; }
        #chatPanel { background-color: %4; border-left: 1px solid %7; }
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

    updateThemeButtonAppearance();
}

void MainWindow::updateThemeButtonAppearance()
{
    m_themeButton->setText(m_darkTheme ? QStringLiteral("\u2600") : QStringLiteral("\U0001F319")); // ☀ / 🌙 — показываем иконку ПРОТИВОПОЛОЖНОГО режима (как переход "в")
    m_themeButton->setToolTip(m_darkTheme ? tr("Switch to Light Theme") : tr("Switch to Dark Theme"));
}

// ---------------------------------------------------------------------
// Статус-бар
// ---------------------------------------------------------------------

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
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

    QWidget *parentWidget = info->placement == ToolInfo::Bottom ? static_cast<QWidget *>(m_bottom)
                                                                : static_cast<QWidget *>(activePane());
    ToolView *view = info->create(this, parentWidget); // ToolHost* из private-базы — внутри класса можно
    if (!view)
        return;
    view->applyTheme(m_currentTheme);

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
    if (DocumentView *v = findOpenView(path)) {
        if (!v->isDirty() && m_backend && m_backend->isConnected())
            v->loadFromBackend(m_backend, path, -1);
    }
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
