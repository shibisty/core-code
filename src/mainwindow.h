#pragma once

#include <QMainWindow>
#include <functional>
#include "filebackend.h"
#include "connectionprofile.h"
#include "theme.h"
#include "toolview.h"
#include "aitools.h"

class QLabel;
class QMenuBar;
class QToolBar;
class QToolButton;
class QTranslator;
class QTabWidget;
class QSplitter;
class QStackedWidget;
class QAction;
class QMenu;
class QComboBox;
class QTimer;
class Pane;
class Workspace;
class WorkspaceDock;
class ChatPanel;
class BottomPanel;
class BackendWorker;
class DocumentView;
class FileTreePanel;

class MainWindow : public QMainWindow, private ToolHost, private AiHost
{
    Q_OBJECT
public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // Открывает один локальный файл в режиме "прямого" редактирования — как
    // если бы вы подключились к папке этого файла как к Local Folder и сразу
    // открыли его. Используется для интеграции с внешними программами
    // (например, FileZilla "Edit" передаёт путь к скачанному временному
    // файлу через аргумент командной строки).
    void openStandaloneLocalFile(const QString &path);
    void restoreSession(); // прошлая сессия: подключение, области, панели и вкладки
    void showFirstRunSetupIfNeeded(); // окно доступности и экскурсия при первом запуске
    void startTour();                 // Help → Quick Tour

signals:
    void reconnectFinished(bool ok); // фоновое переподключение закончилось (успех или сдались)
    void connectStage(const QString &text); // этап идущего подключения (для окон ожидания)

private slots:
    void onConnect();
    void onDisconnect();

    void onFileActivated(const QString &path, qint64 sizeHint);
    void onTreeContextMenu(const QString &path, bool isDir, const QPoint &globalPos);

    void onNewFile();
    void onNewFolder();
    void onDeleteSelected();
    void onRefresh();

    void onSave();
    void onSaveAs();

    void onTabChanged(int index);

    void onThemeSelected(int index);

    void onImportFileZilla();
    void onImportPutty();
    void onExportFileZilla();
    void onExportPutty();

    void onTreeBackendDisconnected(); // сигнал от FileTreePanel: listDir() наткнулся на разорванное соединение

    void updateStatusBar();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    void buildUi();
    void buildActions();
    void buildLanguageMenu(QMenuBar *menuBar);
    void applyTheme(const QString &themeId);
    void updateThemeSelector();                // список тем в верхней панели (тексты зависят от языка)
    void setLanguage(const QString &code);

    // --- Доступность и масштаб областей ---
    void applyAppearanceSettings();            // всё из настроек: тема, шрифт интерфейса, редактор, масштабы
    void applyAreaZoom(int area);              // UiZoom::Area
    void zoomArea(int area, int delta);        // delta 0 — сбросить
    int areaOf(const QWidget *w) const;        // -1 — не наша область
    int focusedArea() const;
    void showAccessibilityDialog(bool firstRun);
    void retranslateUi();
    void updateWindowTitle();
    bool installTranslatorForLanguage(const QString &code);
    void setConnectedState(bool connected);

    // Проверяет, что m_backend жив и подключён; если соединение разорвано —
    // спрашивает пользователя и пытается переподключиться тем же профилем
    // (m_currentProfile), что использовался при исходном подключении.
    // Возвращает true, если после вызова можно продолжать работать с
    // m_backend (либо оно и так было живо, либо реконнект удался).
    bool ensureConnected();

    // --- Автоматическое переподключение (как в FileZilla) ---
    // Обрыв замечается по ошибке операции или keepalive-таймеру; переподключение идёт
    // в фоне по тому же профилю, несколько попыток с паузами. Пользователь видит
    // строку в статус-баре, а предупреждение — только если сервер так и не ответил.
    void startReconnect();                      // в фоне, без окон
    void reconnectAttempt();
    void onReconnectResult(int generation, FileBackend *backend, const QString &error);
    void cancelReconnect();
    bool userCancelled() const; // последнюю операцию подключения отменили кнопкой Cancel
    void updateConnIndicator(const QString &detail = QString()); // по текущему состоянию подключения
    void showConnectionMenu(const QPoint &globalPos);
    QString connectionAddress() const;  // user@host:port или путь — подсказка индикатора
    void onKeepAlive();
    // Выполнить операцию; если она упала из-за обрыва — переподключиться и повторить один раз
    bool withReconnect(const std::function<bool()> &op);

    // Открывает файл в подходящем вьювере (через ViewerRegistry) либо
    // переключается на уже открытую вкладку с этим файлом.
    void openFile(const QString &path, qint64 sizeHint);
    void openFileAsHex(const QString &path, qint64 sizeHint); // принудительно, вне зависимости от расширения

    void updateTabTitle(DocumentView *view);
    DocumentView *currentView() const;

    // --- Рабочие области (до 4 панелей со вкладками в каждой) ---
    QList<Pane *> allPanes() const;            // по всем областям
    Pane *activePane() const;                  // активная панель текущей области
    Pane *paneOf(QWidget *w) const;            // панель, в которой лежит виджет
    DocumentView *findOpenView(const QString &path, bool hexOnly = false) const;
    void revealView(DocumentView *view);       // переключить область, панель и вкладку

    Workspace *newWorkspace();
    void switchToWorkspace(Workspace *ws);
    void switchWorkspaceBy(int step);
    void closeWorkspace(Workspace *ws);
    void renameWorkspace(Workspace *ws);
    void refreshDock();
    void setupPane(Pane *pane);                // подключает сигналы вкладок новой панели
    void closeTab(Pane *pane, int index);
    void onTabContextMenu(Pane *pane, int index, const QPoint &globalPos);
    void onFocusChanged(QWidget *old, QWidget *now);

    // Закрывает все вкладки; если среди них есть несохранённые изменения —
    // спрашивает подтверждение один раз. Возвращает false, если пользователь
    // отменил (тогда ничего не закрыто и вызывающий код должен прервать
    // операцию, например не переключать подключение).
    bool closeAllTabs();
    bool saveAll();                            // false — какой-то файл не сохранился
    bool saveView(DocumentView *view);         // с проверкой «изменён на сервере после открытия»

    // --- Изменения открытых файлов снаружи (на сервере) ---
    void watchView(DocumentView *view);        // сигналы полосы, отметка времени после открытия
    void stampView(DocumentView *view);        // запомнить, каким файл сейчас на сервере (в фоне)
    void checkView(DocumentView *view);        // сравнить с сервером (в фоне)
    void checkVisibleViews();                  // по таймеру: вкладки на виду
    void checkAllViews();                      // окно стало активным
    void onRemoteStat(DocumentView *view, const RemoteStat &st);
    void reloadView(DocumentView *view);
    int compareWithServer(class TextEditorView *view, bool offerChoices); // DiffDialog::Choice
    bool confirmOverwrite(DocumentView *view); // перед сохранением: на сервере уже другая версия?
    QTimer *m_changeTimer = nullptr;
    void flashStatus(const QString &text, int ms = 4000); // сообщение в строке состояния на время
    QLabel *m_flashLabel = nullptr;
    QTimer *m_flashTimer = nullptr;
    void saveSession();
    void activateBackend(FileBackend *backend, const ConnectionProfile &profile,
                         const QString &root, const QString &displayName);

    // --- Инструменты (git, терминал, команды...) ---
    BackendWorker *toolConnection() override;
    ConnectionProfile currentProfile() const override;
    QString currentRoot() const override { return m_remoteRoot; }
    QString currentDirectory() const override;
    const Theme &currentTheme() const override { return m_currentTheme; }
    void resetToolConnection();
    void restoreToolConnection(); // то же после переподключения к тому же серверу                // подключение сменилось — старое отбросить
    void openTool(const QString &id);
    QList<ToolView *> allTools() const;
    void setBottomVisible(bool on);

    // --- Чат с ИИ (AiHost) ---
    ToolHost *aiToolHost() override { return this; }
    QString aiConnectionName() const override;
    QString aiCurrentFile() const override;
    QString aiSelectedText() const override;
    QStringList aiOpenFiles() const override;
    bool aiIsFileDirty(const QString &path) const override;
    void aiOpenFile(const QString &path, int line) override;
    void aiFileChanged(const QString &path) override;
    void openPathFromChat(const QString &localPath);
    void openFileAt(const QString &path, int line) override { aiOpenFile(path, line); }
    void workingTreeChanged() override; // git pull/checkout/discard: дерево и открытые вкладки

    // --- Поиск, кодировка, шрифт ---
    class TextEditorView *currentTextView() const;
    void findInFiles();
    void goToLine();
    void fillEncodingMenu(QMenu *menu);
    void zoomEditors(int delta);           // 0 — сбросить
    void chooseEditorFont();
    void applyEditorSettingsToAll();

    // --- Операции с файлами в дереве ---
    void renameSelected();
    void moveItem(const QString &from, const QString &targetDir);
    void uploadLocal(const QStringList &localPaths, const QString &targetDir);
    void uploadDialog(bool folder, const QString &targetDir);
    void downloadRemote(const QString &remotePath, bool isDir);
    void pathsRenamed(const QString &from, const QString &to); // поправить открытые вкладки

    FileBackend *m_backend = nullptr;
    ConnectionProfile m_currentProfile; // для реконнекта после разрыва соединения
    QString m_remoteRoot;
    QString m_connectionDisplayName;
    bool m_darkTheme = false;
    QString m_themeId = QStringLiteral("system");
    Theme m_currentTheme;
    QList<QTranslator *> m_translators; // the language, then its fallbacks (ssheditor_*.qm)
    QTranslator *m_qtTranslator = nullptr; // стандартные кнопки и диалоги Qt (OK, Отмена, Закрыть…)

    FileTreePanel *m_treePanel;
    QSplitter *m_splitter = nullptr;           // дерево | рабочие области | чат
    QStackedWidget *m_stack = nullptr;         // по одной странице на рабочую область
    ChatPanel *m_chatPanel = nullptr;          // чат с LLM — вкладка правой панели
    class SidePanel *m_rightPanel = nullptr;   // правая панель: Claude, Git…
    void showRightPanel(const QString &pageId); // показать панель и открыть вкладку
    WorkspaceDock *m_dock = nullptr;           // плитки областей внизу окна
    QList<Workspace *> m_workspaces;
    Workspace *m_ws = nullptr;                 // текущая область
    int m_workspaceCounter = 0;
    bool m_sessionSaved = false;
    int m_wheelAccum = 0;
    QAction *m_actChat = nullptr;
    QSplitter *m_centerSplit = nullptr;        // рабочие области / нижняя панель
    BottomPanel *m_bottom = nullptr;
    QAction *m_actBottom = nullptr;
    BackendWorker *m_toolWorker = nullptr;     // отдельное подключение для инструментов

    QLabel *m_statusLenLines;
    QLabel *m_statusLnCol;
    QLabel *m_statusCharsetEol;

    QAction *m_actConnect;
    QAction *m_actDisconnect;
    QAction *m_actSave;
    QAction *m_actSaveAs;
    QAction *m_actNewFile;
    QAction *m_actNewFolder;
    QAction *m_actDelete;
    QAction *m_actRefresh;
    QComboBox *m_themeCombo = nullptr;          // выбор темы в правом углу строки меню
    QToolButton *m_a11yButton = nullptr;        // «Aa» — доступность и оформление

    QToolBar *m_toolbar = nullptr;

    QTimer *m_keepAliveTimer = nullptr;
    class ConnectionIndicator *m_connIndicator = nullptr; // точка состояния подключения слева внизу
    class ConnectTask *m_reconnectTask = nullptr;
    bool m_reconnecting = false;
    int m_reconnectTry = 0;
    int m_reconnectGen = 0;            // отменённые/устаревшие попытки игнорируются
    QString m_reconnectError;
};
