# Core Code

A desktop code editor for files on your own disk and on remote servers, built with C++17 and Qt 6.
It opens a local folder, an SSH/SFTP server or an FTP server as a file tree. You edit files in tabs,
look through git history and run terminals, all in one window.

> Formerly *SSH Editor*. Settings are still stored under the old name, so existing connections and
> preferences carry over.

## Features

**Connections**
- Local folder, SSH/SFTP (libssh2, password or key, including PuTTY `.ppk` keys) and FTP.
- Saved connection profiles. Passwords are kept in the Windows Credential Manager (or QtKeychain
  on other systems), not in plain text. Old plain-text passwords are moved there on first start.
- Import and export of FileZilla site lists and PuTTY sessions.
- Automatic reconnect offer when a connection drops.

**Editing**
- Text editor on QScintilla with syntax highlighting for about 40 languages, line-ending detection
  and switching.
- Image viewer and a read-only hex viewer (first 2 MB). "Open as Hex" works for any file.
- Large files are transferred in chunks, not loaded into memory at once.

**Workspace**
- Up to 4 panes with tabs in each workspace. Split with `Ctrl+\`, move tabs between panes from the
  tab's context menu.
- Up to 12 workspaces, switched from the tile strip at the bottom of the window
  (`Ctrl+Shift+N` new, `Ctrl+Shift+PgUp` / `PgDown` to switch).
- Right sidebar reserved for the LLM chat (`Ctrl+Shift+L`), currently a placeholder.
- Bottom tool panel (`Ctrl+J`) for terminals and commands.
- Light and dark themes (`themes/*.ini`), English and Russian UI, switched live.

**Tools** (menu *Tools*)
| Tool | Shortcut | What it does |
|---|---|---|
| Git | `Ctrl+Shift+G` | Read-only history browser: commit list of the current branch, all branches, a local or remote branch, or a tag. Search by message, `@author` or commit hash. Shows details, changed files and a highlighted diff. `Alt+←` / `Alt+→` go back and forward through visited commits, and parent hashes are links. |
| Terminal: CMD / PowerShell | `` Ctrl+` `` (CMD) | Local shell in ConPTY with a full VT100/xterm emulator (colors, cursor, alternate screen, so vim and htop work). |
| Terminal: CMD / PowerShell (administrator) | | The same, elevated through a UAC prompt. |
| Terminal: SSH | | Shell on the server of the current SSH connection, with a PTY. |
| Run Command | `Ctrl+Shift+R` | Runs one command in the current folder (locally or over SSH) and shows its output. |

Several terminals can be open at once. Tools that talk to the server (Git, SSH terminal,
Run Command) use their own connection in a worker thread, so the window never freezes and the file
tree is not affected.

## Building

Requirements:
- Qt 6 (Widgets, Network); developed with Qt 6.11 and the MinGW 64-bit kit
- QScintilla for Qt 6
- libssh2 built with the OpenSSL backend
- OpenSSL 3

On Windows the easiest way to get libssh2 and OpenSSL is MSYS2:

```sh
pacman -S mingw-w64-x86_64-libssh2 mingw-w64-x86_64-openssl
```

Then configure with CMake (or open `CMakeLists.txt` in Qt Creator):

```sh
cmake -S . -B build -DOPENSSL_ROOT_DIR=C:/msys64/mingw64 \
      -DCMAKE_PREFIX_PATH="C:/Qt/6.11.1/mingw_64;C:/msys64/mingw64"
cmake --build build
```

If QScintilla is not found automatically, pass `-DQSCINTILLA_INCLUDE_DIR=...` and
`-DQSCINTILLA_LIBRARY=...`.

**Running.** The executable needs the Qt DLLs next to it (run `windeployqt`, and make sure
`Qt6PrintSupport.dll` is there, which QScintilla needs), plus `libssh2`, `libcrypto-3-x64.dll` and
`libssl-3-x64.dll` (copies of the OpenSSL DLLs are in `libs/`). Administrator terminals start a second
copy of the same executable through UAC, which cannot see Qt Creator's `PATH`, so they only
work when all DLLs sit next to the executable.

On Linux, link the `util` library (done in `CMakeLists.txt`) and install `libssh2-dev`,
`libssl-dev` and QScintilla for Qt 6. QtKeychain is optional: if found, it stores passwords;
otherwise they stay in the settings file.

## Using it as an external editor

Pass a file path as the first argument to open it directly:

```
SshEditor.exe "C:\path\to\file.txt"
```

For example, in FileZilla go to *Edit → Settings → File editing → Use custom editor* and point it at
`SshEditor.exe`.

## Architecture

```
src/
  main.cpp            Entry point. The only place where backends, viewers and tools are registered.
                      Also starts the elevated terminal helper (--pty-helper).
  mainwindow.*        Orchestration: menus, workspaces and panes, bottom panel, themes, language.
                      Implements ToolHost for the tools.

  core/
    filebackend.h       FileBackend: the interface shared by all connection types
    commandexecutor.h   CommandExecutor: optional capability "run a program where the files are"
    shellsession.h      ShellSession: interactive shell (used by the SSH terminal)
    backendworker.*     BackendWorker: a dedicated connection + thread for a tool; jobs run in
                        order, results come back to the UI thread
    backendregistry.*   Connection types: id -> factory
    secretstore.*       Passwords: Windows Credential Manager / QtKeychain
    theme.h, thememanager.*, languages.h

  backends/
    localbackend.*      Local folder (exec through QProcess)
    sshmanager.*        SSH/SFTP on libssh2 (exec channel, shell channel with PTY)
    ftpbackend.*        FTP on QTcpSocket

  connections/          Profiles (storage, FileZilla/PuTTY import/export), connection list,
                        profile editor

  documents/
    documentview.h      DocumentView: the base class for anything shown in a tab
    viewerregistry.*    File extension -> viewer factory
    texteditorview.*, imageview.*, hexview.*

  tools/
    toolview.h          ToolHost (what a tool can ask the app) and ToolView (a tab without a file)
    toolregistry.*      Tools: id, title, placement (tab or bottom panel), shortcut, multi-instance
    gitclient.*, gitview.*        Git history browser
    terminalview.*, shellsessions.cpp   Terminal tab and the SSH shell session
    commandview.*       Run Command

  terminal/             Terminal emulator and ConPTY/forkpty process, taken from the Explorer 2 project
    pty.*               PtyProcess, elevated helper over named pipes
    terminalwidget.*    VT100/xterm emulator widget

  widgets/
    filetreepanel.*     File tree of the current connection
    pane.*, workspace.*, workspacedock.*   Panes, workspaces, workspace tiles
    bottompanel.*, chatpanel.*

themes/          light.ini, dark.ini
translations/    ssheditor_ru.ts / .qm
libs/            OpenSSL DLLs for deployment
```

### Extending

All extension points are registries filled once in `main.cpp`.

**A new connection type** (for example S3): subclass `FileBackend`, implement its pure virtual methods
and `connectUsingProfile()` (how your backend reads the common profile fields is up to you), add
the files to `CMakeLists.txt` and register it:

```cpp
reg.registerType("s3", QObject::tr("AWS S3"), [] { return new AwsS3Backend(); });
```

If it can run commands, also inherit `CommandExecutor`, and Git and Run Command will work with it.
The one manual step left is a page of input fields in `ProfileEditorDialog`.

**A new viewer** (for example PDF): subclass `DocumentView`, implement `loadFromBackend()` (and
`saveToBackend()` / `canSave()` if it is editable), then:

```cpp
reg.registerExtensions({"pdf"}, [](QWidget *parent) { return new PdfView(parent); });
```

**A new tool**: subclass `ToolView`, use `ToolHost::toolConnection()` for anything that touches the
server (never the UI connection), and register a `ToolInfo` in `registerBuiltinTools()`. It
appears in the *Tools* menu automatically.

## Known limitations

- The hex viewer shows only the first 2 MB of a file.
- Git is read-only: no staging, committing or checkout yet.
- The LLM chat sidebar is an empty placeholder.
- Workspaces and their open tabs are not restored after restart.
- Some newer UI strings are not translated to Russian yet, and the terminal's own messages are in Russian only.
- Plugins are compiled in; there is no runtime plugin loading.
- The connection form in `ProfileEditorDialog` is written by hand per type, not generated from a schema.

## Roadmap

1. ~~Foundation: worker threads, capability interfaces, tool tabs, bottom panel, secret storage~~
2. ~~Git history browser~~
3. ~~Terminal~~
4. LLM chat (Anthropic and OpenAI-compatible providers) in the right sidebar
5. MCP client, so the chat can use tools
6. Git write operations, workspace persistence
