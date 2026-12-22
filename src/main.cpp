#include <QApplication>
#include <QTimer>
#include <QIcon>
#include <cstring>
#include "mainwindow.h"
#include "backendregistry.h"
#include "viewerregistry.h"
#include "localbackend.h"
#include "sshmanager.h"
#include "ftpbackend.h"
#include "texteditorview.h"
#include "imageview.h"
#include "hexview.h"
#include "toolregistry.h"
#include "commandview.h"
#include "gitview.h"
#include "findinfilesview.h"
#include "terminalview.h"
#include "ptyprocess.h"
#include "mcpserver.h"

// Единственное место, где нужно зарегистрировать новый тип подключения или
// новый тип просмотра файлов, чтобы он появился во всём приложении.
static void registerBuiltinBackends()
{
    auto &reg = BackendRegistry::instance();
    reg.registerType("local", QObject::tr("Local Folder"), [] { return new LocalBackend(); });
    reg.registerType("ssh", QObject::tr("SSH"), [] { return new SshManager(); });
    reg.registerType("ftp", QObject::tr("FTP"), [] { return new FtpBackend(); });

    // Пример добавления нового коннектора в будущем (AWS S3, Git, ...):
    // reg.registerType("s3", QObject::tr("AWS S3"), [] { return new AwsS3Backend(); });
    // — не забудьте также добавить страницу полей в ProfileEditorDialog.
}

static void registerBuiltinViewers()
{
    auto &reg = ViewerRegistry::instance();

    reg.setDefaultFactory([](QWidget *parent) { return new TextEditorView(parent); });

    reg.registerExtensions({"png", "jpg", "jpeg", "bmp", "gif", "ico", "pbm", "pgm", "ppm", "xbm", "xpm"},
                            [](QWidget *parent) { return new ImageView(parent); });

    reg.registerExtensions({"exe", "dll", "so", "bin", "dat", "class", "o", "obj"},
                            [](QWidget *parent) { return new HexView(parent); });

    // Пример добавления нового типа просмотра в будущем (терминал, PDF, ...):
    // reg.registerExtensions({"pdf"}, [](QWidget *parent) { return new PdfView(parent); });
}

// Инструменты (вкладки без файла). Новый инструмент: класс от ToolView +
// одна запись здесь + пункт в меню Tools появится сам.
static void registerBuiltinTools()
{
    ToolInfo cmd;
    cmd.id = QStringLiteral("command");
    cmd.titleKey = QT_TRANSLATE_NOOP("Tools", "Run Command");
    cmd.placement = ToolInfo::Bottom;
    cmd.shortcut = QStringLiteral("Ctrl+Shift+R");
    cmd.create = [](ToolHost *host, QWidget *parent) -> ToolView * { return new CommandView(host, parent); };
    ToolRegistry::instance().registerTool(cmd);

    ToolInfo find;
    find.id = QStringLiteral("findinfiles");
    find.titleKey = QT_TRANSLATE_NOOP("Tools", "Find in Files");
    find.placement = ToolInfo::Bottom; // Ctrl+Shift+F — в меню Search
    find.create = [](ToolHost *host, QWidget *parent) -> ToolView * { return new FindInFilesView(host, parent); };
    ToolRegistry::instance().registerTool(find);

    ToolInfo git;
    git.id = QStringLiteral("git");
    git.titleKey = QT_TRANSLATE_NOOP("Tools", "Git");
    git.placement = ToolInfo::Side; // вкладка справа, рядом с Claude
    git.shortcut = QStringLiteral("Ctrl+Shift+G");
    git.create = [](ToolHost *host, QWidget *parent) -> ToolView * { return new GitView(host, parent); };
    ToolRegistry::instance().registerTool(git);

    // Терминалы: можно открыть несколько; cmd/PowerShell — только на Windows
    auto addTerm = [](const char *id, const char *key, TerminalView::Kind kind, bool admin,
                      const QString &shortcut) {
        ToolInfo t;
        t.id = QString::fromLatin1(id);
        t.titleKey = key;
        t.placement = ToolInfo::Bottom;
        t.multi = true;
        t.shortcut = shortcut;
        t.create = [kind, admin](ToolHost *host, QWidget *parent) -> ToolView * {
            return new TerminalView(host, kind, admin, parent);
        };
        ToolRegistry::instance().registerTool(t);
    };
#ifdef Q_OS_WIN
    addTerm("terminal.cmd", QT_TRANSLATE_NOOP("Tools", "Terminal: CMD"), TerminalView::Cmd, false, QStringLiteral("Ctrl+`"));
    addTerm("terminal.ps", QT_TRANSLATE_NOOP("Tools", "Terminal: PowerShell"), TerminalView::PowerShell, false, QString());
    addTerm("terminal.cmd.admin", QT_TRANSLATE_NOOP("Tools", "Terminal: CMD (administrator)"), TerminalView::Cmd, true, QString());
    addTerm("terminal.ps.admin", QT_TRANSLATE_NOOP("Tools", "Terminal: PowerShell (administrator)"), TerminalView::PowerShell, true, QString());
#else
    addTerm("terminal.shell", QT_TRANSLATE_NOOP("Tools", "Terminal: Shell"), TerminalView::Shell, false, QStringLiteral("Ctrl+`"));
#endif
    addTerm("terminal.ssh", QT_TRANSLATE_NOOP("Tools", "Terminal: SSH (server)"), TerminalView::Ssh, false, QString());
}

int main(int argc, char *argv[])
{
    // Повышенный посредник терминала администратора: без окон, сразу к делу
    if (argc > 1 && std::strcmp(argv[1], "--pty-helper") == 0)
        return runPtyHelper(argc, argv);
    // MCP по stdio для клиентов, которые запускают сервер сами (Claude Desktop…):
    // мост к MCP-серверу запущенной программы
    if (argc > 1 && std::strcmp(argv[1], "--mcp") == 0)
        return McpServer::runStdioBridge(argc, argv);

    QApplication app(argc, argv);
    // Имена для QSettings не меняем — иначе пропадут сохранённые подключения и настройки
    QApplication::setApplicationName("SSH Editor");
    QApplication::setOrganizationName("SshEditor");
#ifdef CORECODE_VERSION
    QApplication::setApplicationVersion(QStringLiteral(CORECODE_VERSION));
#endif
    QApplication::setDesktopFileName(QStringLiteral("corecode")); // Linux: связь окна с corecode.desktop

    QIcon appIcon;
    for (int s : {16, 24, 32, 48, 64, 128, 256, 512})
        appIcon.addFile(QStringLiteral(":/icons/corecode-%1.png").arg(s), QSize(s, s));
    QApplication::setWindowIcon(appIcon);

    registerBuiltinBackends();
    registerBuiltinViewers();
    registerBuiltinTools();

    // Загрузка языка и темы — внутри MainWindow (конструктор ставит
    // переводчик до построения UI, а смена языка в меню применяется на
    // лету через retranslateUi() — без перезапуска приложения).
    MainWindow w;
    w.show();

    // Если приложение запущено с путём к файлу как аргументом командной
    // строки — открываем его сразу. Это позволяет использовать Core Code
    // как внешний редактор из других программ (например, FileZilla:
    // Edit -> Settings -> File editing -> Use custom editor, указать путь
    // к SshEditor.exe; FileZilla будет вызывать его как
    // "SshEditor.exe" "путь_к_временному_файлу").
    const QStringList args = QApplication::arguments();
    QTimer::singleShot(0, &w, [&w, args] {
        // Первый запуск: язык, тема, размер текста — до всего остального
        w.showFirstRunSetupIfNeeded();
        if (args.size() > 1)
            w.openStandaloneLocalFile(args.at(1));
        else
            w.restoreSession(); // прошлая сессия: подключение и вкладки (File → Restore Session on Startup)
    });

    return app.exec();
}
