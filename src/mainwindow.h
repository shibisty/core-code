#pragma once

#include <QMainWindow>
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

    void onToggleTheme();

    void onImportFileZilla();
    void onImportPutty();
    void onExportFileZilla();
    void onExportPutty();

    void onTreeBackendDisconnected(); // сигнал от FileTreePanel: listDir() наткнулся на разорванное соединение

    void updateStatusBar();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void buildActions();
    void buildLanguageMenu(QMenuBar *menuBar);
    void applyTheme(bool dark);
    void updateThemeButtonAppearance();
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

    // --- Инструменты (git, терминал, команды...) ---
    BackendWorker *toolConnection() override;
    ConnectionProfile currentProfile() const override;
    QString currentRoot() const override { return m_remoteRoot; }
    QString currentDirectory() const override;
    const Theme &currentTheme() const override { return m_currentTheme; }
    void resetToolConnection();                // подключение сменилось — старое отбросить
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

    FileBackend *m_backend = nullptr;
    ConnectionProfile m_currentProfile; // для реконнекта после разрыва соединения
    QString m_remoteRoot;
    QString m_connectionDisplayName;
    bool m_darkTheme = false;
    Theme m_currentTheme;
    QTranslator *m_translator = nullptr;

    FileTreePanel *m_treePanel;
    QSplitter *m_splitter = nullptr;           // дерево | рабочие области | чат
    QStackedWidget *m_stack = nullptr;         // по одной странице на рабочую область
    ChatPanel *m_chatPanel = nullptr;          // правый сайдбар под чат с LLM
    WorkspaceDock *m_dock = nullptr;           // плитки областей внизу окна
    QList<Workspace *> m_workspaces;
    Workspace *m_ws = nullptr;                 // текущая область
    int m_workspaceCounter = 0;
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
    QToolButton *m_themeButton;

    QToolBar *m_toolbar = nullptr;
};
