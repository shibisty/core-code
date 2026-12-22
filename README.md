<p align="center">
  <img src="resources/icons/corecode-128.png" width="96" alt="Core Code logo">
</p>

<h1 align="center">Core Code</h1>

A desktop code editor for files on your own disk and on remote servers, built with C++17 and Qt 6.
It opens a local folder, an SSH/SFTP server or an FTP server as a file tree. You edit files in tabs,
look through git history and run terminals, all in one window.

> Formerly *SSH Editor*. Settings are still stored under the old name, so existing connections and
> preferences carry over.

## Screenshots

| | |
|---|---|
| ![Main window: file tree, editor panes and workspaces](docs/screenshots/main-window.png) | ![Git history browser](docs/screenshots/git.png) |
| *File tree, split panes and workspace tiles* | *Git history: commits, changed files, diff* |
| ![Terminal in the bottom panel](docs/screenshots/terminals.png) | ![Dark theme](docs/screenshots/dark-theme.png) |
| *Terminal in the bottom panel* | *Dark theme* |

## Features

**Connections**
- Local folder, SSH/SFTP (libssh2, password or key, including PuTTY `.ppk` keys) and FTP.
- Saved connection profiles. Passwords are kept in the Windows Credential Manager (or QtKeychain
  on other systems), not in plain text. Old plain-text passwords are moved there on first start.
- Import and export of FileZilla site lists and PuTTY sessions.
- File operations on the connection (reading folders, opening, saving, deleting, renaming) run in a background
  thread, so a slow server does not freeze the window. If one takes longer than about half a second, a small
  window says what is happening (*Reading folder /srv/app… 3 s*) and can cancel it.
- Connecting never freezes the window: it runs in the background with its stages shown (looking up the host,
  connecting, SSH handshake, signing in, opening SFTP) and a seconds counter, and can be cancelled. The TCP
  connect gives up after 15 s per address.
- Connection status in the bottom left corner: a green dot when connected (name, type, `user@host`), a spinner
  while connecting or reconnecting (stage, attempt, countdown to the next attempt), red when the connection is
  lost. Click it to reconnect, stop, disconnect or open the connection list.
- Automatic reconnect when a connection drops, like FileZilla: the next action (opening, saving, expanding
  a folder) reconnects silently, and an idle dropped connection is retried in the background.
- File operations in the tree: rename (`F2`), delete (`Del`), move by drag and drop, upload files or
  folders by dragging them from Explorer/Finder or with *Upload Files Here…*, download files and folders,
  copy path or name.

**Editing**
- Text editor on QScintilla with syntax highlighting for about 40 languages, line-ending detection
  and switching.
- Find and replace bar (`Ctrl+F`, `Ctrl+H`, `F3` / `Shift+F3`): match case, whole word, regular
  expressions, match counter, *Replace All* as one undo step. *Go to Line* (`Ctrl+G`).
- *Find in Files* (`Ctrl+Shift+F`) over the current connection (grep over SSH, results grouped by file,
  a double click opens the line).
- Encodings: UTF-8 (with or without BOM), UTF-16, Windows-1251, KOI8-R/U, CP866, Windows-1250/1252,
  ISO-8859-1/5. The encoding is detected on open, shown in the status bar, and can be changed with
  *Encoding → Reopen with / Convert to*. Saving keeps the file's encoding and BOM.
- Open files are watched for changes on the server (a `git pull`, a colleague, a script, Claude Code over MCP):
  visible tabs are checked every 5 seconds, all tabs when the window becomes active. A tab without unsaved changes
  reloads by itself, keeping the cursor line; a tab with changes shows a bar with *Reload*, *Compare…* and *Keep
  Mine*, or *Save to Recreate* if the file was deleted. Saving over a version you have not seen asks first and
  offers a line-by-line comparison.
- Monospace editor font (*View → Editor Font…*) and zoom (`Ctrl+=`, `Ctrl+-`, `Ctrl+0`), kept between runs.
- Image viewer and a read-only hex viewer for files of any size (only the visible part is read from disk): byte
  cursor with arrows / PgUp / PgDn / Ctrl+Home / Ctrl+End, offset and value in the status bar, *Go to Offset*
  (`Ctrl+G`, decimal or `0x…`). "Open as Hex" works for any file.
- Large files are transferred in chunks, not loaded into memory at once.

**Workspace**
- Up to 4 panes with tabs in each workspace. Split with `Ctrl+\`, move tabs between panes from the
  tab's context menu.
- Up to 12 workspaces, switched from the tile strip at the bottom of the window
  (`Ctrl+Shift+N` new, `Ctrl+Shift+PgUp` / `PgDown` to switch).
- Right panel with tabs: the Claude chat (`Ctrl+Shift+L`, see below) and Git (`Ctrl+Shift+G`). In a narrow panel
  Git stacks the commit list, details and diff; widen the panel to get them side by side.
- Bottom tool panel (`Ctrl+J`) for terminals and commands.
- Theme list in the top right corner of the window: System (follows the OS light/dark setting), Light, Dark,
  High Contrast Dark and High Contrast Light. Colors live in `themes/*.ini` next to the program; any other
  `themes/<name>.ini` shows up in the list too. English and Russian UI, switched live.
- The session is restored on start: the connection, workspaces, split panes, open tabs (with cursor line and
  encoding) and expanded folders (*File → Restore Session on Startup*). Closing the window with unsaved files
  asks to save them; *File → Save All* (`Ctrl+Alt+S`).

**Accessibility**
- On first start a short setup window asks for the language, theme, interface text size, editor font and size,
  sizes of the side panels and the cursor width and blinking. It is always available from the **Aa** button in
  the top bar and *View → Accessibility & Appearance…*. Changes apply at once; *Cancel* restores the previous ones.
- Each part of the window has its own zoom: code, file tree, chat and bottom panel (terminals, search).
  `Ctrl` + mouse wheel zooms the part under the pointer; `Ctrl+=`, `Ctrl+-` and `Ctrl+0` the part with the focus.
  *View → Reset Zoom Everywhere* resets all of them.
- High contrast themes use pure black or white backgrounds with text contrast above 7:1; focused input fields
  get an accent border.
- After the setup window a short tour (8 steps) points at the connection status, file tree, tabs and panes,
  workspaces, the Claude and Git panel, the menus and the theme switcher. `Enter` or `→` goes on, `←` back,
  `Esc` skips it. It runs once; *Help → Quick Tour* starts it again.

**AI chat**
- Claude (Anthropic API) or any OpenAI-compatible service: OpenAI, OpenRouter, or local Ollama and LM Studio.
  Settings: the gear button in the chat. The API key is kept in the system credential store.
- The assistant sees the connection, the open files and the selected text, and works with the files of the current
  connection (local folder or SSH/FTP server) through tools: list folders, read and search files, read-only git,
  open a file in the editor, write and edit files, create and delete, run commands.
- Permissions: read only, ask before every change (default), or allow everything. Changes are confirmed right in the chat.
- Streaming answers, Markdown, chat history, local files can be dropped into the chat as attachments.
- **MCP servers** (Model Context Protocol) add more tools to the chat: databases, issue trackers, browsers,
  documentation. *AI settings → MCP Servers…*: add a program on this computer (stdio, e.g.
  `npx -y @modelcontextprotocol/server-github`) or a remote server (Streamable HTTP with an optional bearer
  token), or import the list from Claude Desktop (`claude_desktop_config.json`), Claude Code (`.mcp.json`) or
  Cursor (`mcp.json`). Servers start in the background with the app; their status, tools and error output are
  shown in the dialog. Their tools follow the same permissions: tools the server marks read-only run at once,
  others ask. Environment variables and tokens are kept in the system credential store.

**MCP server: Claude Code on your server's code**
- Core Code is also an MCP server, so Claude Code, Cursor, Claude Desktop and other clients can work with the
  files of the **current connection**: on an SSH connection they list, read, search and edit the code on the
  server, and `git` and `run_command` run there, through the editor's own SSH connection. No SSH setup in the client.
- Turn it on in *AI settings → MCP server for Claude Code…*. It listens on `http://127.0.0.1:39317/mcp` (this
  computer only) and needs the access key shown there.
- **Claude Code:** *Copy command for Claude Code* gives a ready line to run once:
  `claude mcp add --transport http corecode http://127.0.0.1:39317/mcp --header "Authorization: Bearer <key>"`.
- **Claude Desktop, Cursor and other stdio clients:** *Copy JSON* gives an `mcpServers` entry that starts
  `SshEditor --mcp`, a small bridge to the running app (it starts Core Code if it is closed).
- Tools: `get_state`, `list_directory`, `read_text_file`, `search_text`, read-only `git`, `open_in_editor`, and the
  changing ones `write_text_file`, `replace_in_file`, `create_folder`, `delete_path`, `run_command`.
  Client permissions are separate from the chat's: read only, ask (a confirmation window in Core Code) or allow all.

**Tools** (menu *Tools*)
| Tool | Shortcut | What it does |
|---|---|---|
| Git | `Ctrl+Shift+G` | Tab in the right panel, next to Claude, with two pages. **Changes**: the current branch with commits to push / pull (`main ↑1 ↓2`), Pull, Push and Fetch, staged and unstaged files with their diff, Stage / Unstage (`Space`), Discard (`Delete`), Commit with a message (`Ctrl+Enter`) and Amend; with nothing staged it offers to commit everything. The branch button switches branches (local and remote) and creates new ones; a new branch is pushed with tracking after asking; a pull on diverged branches asks Merge or Rebase. Pull, checkout and discard refresh the file tree and open tabs. **History**: commit list of the current branch, all branches, a local or remote branch, or a tag. Search by message, `@author` or commit hash. Shows details, changed files and a highlighted diff. `Alt+←` / `Alt+→` go back and forward through visited commits, and parent hashes are links. Git runs where the files are: on the server for SSH. |
| Terminal: CMD / PowerShell / Shell | `` Ctrl+` `` | Local shell (CMD and PowerShell on Windows, your `$SHELL` on Linux and macOS) with a full VT100/xterm emulator (colors, cursor, alternate screen, so vim and htop work). |
| Terminal: CMD / PowerShell (administrator) | | The same, elevated through a UAC prompt. |
| Terminal: SSH | | Shell on the server of the current SSH connection, with a PTY. |
| Find in Files | `Ctrl+Shift+F` | Searches text in the files of a folder of the current connection. |
| Run Command | `Ctrl+Shift+R` | Runs one command in the current folder (locally or over SSH) and shows its output. |

Several terminals can be open at once. Tools that talk to the server (Git, SSH terminal,
Run Command) use their own connection in a worker thread, so the window never freezes and the file
tree is not affected.

## Building and packaging

### Requirements

- Qt 6 (Widgets, Network); developed with Qt 6.11
- QScintilla for Qt 6
- libssh2 with the OpenSSL backend, and OpenSSL 3
- CMake 3.16+ and Ninja (or make)

Optional: QtKeychain for Qt 6 on Linux and macOS, so passwords go to the system keyring.

### Quick build

```sh
./build.sh          # Linux / macOS: release build into build/release  (run | debug | package | clean)
```

```bat
build.bat           :: Windows (MinGW from the Qt installer): build\release  (run | debug | dist | msvc [x64|arm64] | store | clean)
```

`build.bat` expects Qt in `C:\Qt\6.11.1\mingw_64` and OpenSSL in `C:\msys64\mingw64`; override with the
`QTDIR`, `QTTOOLS` and `OPENSSL_DIR` environment variables (all options are listed at the top of the file).

### Developing

Open `CMakeLists.txt` in Qt Creator, or:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=<Qt dir> -DOPENSSL_ROOT_DIR=<OpenSSL dir>
cmake --build build
```

On Windows the build copies libssh2 and the OpenSSL DLLs next to the exe, so it runs straight from
Qt Creator. Themes and translations are built into the executable as a fallback; copies in
`themes/` and `translations/` next to the exe take priority (handy for editing a theme).

**Translations.** Every UI string, including connection and terminal errors, goes through `tr()`.

- **Languages.** The interface is translated into 67 languages besides English:
  am, ar, as, awa, az, be, bgc, bho, bn, ceb, cs, ctg, dcc, de, el, es, fa, ff, fr, gu, ha, hi, hne, hu, id, ig, it, ja, jv,
  kn, ko, mad, mag, mai, mg, ml, mr, ms, mwr, my, ne, nl, om, or, pa, pl, ps, pt (Brazil), ro, ru, sd, sh (Serbo-Croatian,
  Latin script), si, skr, sn, su, ta, te, th, tl, tr, uk, ur, uz, vi, yo, zh (Simplified).
  Russian is reviewed. The rest are machine drafts and show "(beta)" in the language menu until a native speaker reviews them.
  Awadhi, Marwari, Magahi, Haryanvi, Chhattisgarhi, Saraiki, Deccani and Chittagonian were derived from the Hindi,
  Bhojpuri, Urdu and Bengali drafts with each language's grammar, so they need review the most.
- **Languages without their own file** use a close language through a fallback chain in `src/core/languages.h`.
  Zhuang (za) has no file and shows Chinese. Strings missing from a file also fall through to the next language in the
  chain, and then to English.
- **Right-to-left layout.** ar, fa, ur, ps and sd mirror the whole window. The code editor, terminal, hex view and diff
  stay left-to-right.

**Updating after string changes** (Qt Linguist tools):

```sh
lupdate -no-obsolete -locations none src -ts translations/ssheditor_<code>.ts
# translate the new (unfinished) entries in Qt Linguist or any editor
lrelease translations/ssheditor_<code>.ts -qm translations/ssheditor_<code>.qm
```

**Adding a language:**

1. Add its code to `languages.h`, with a fallback if a close language exists.
2. Create `ssheditor_<code>.ts` with `lupdate -target-language <code>` and translate it.
3. Add the `.qm` to the `/translations` prefix in `resources/resources.qrc`.

Qt's own strings come from `qtbase_<code>.qm`, which `windeployqt` copies next to the exe.

### Release packages

| Platform | Command | Result in `dist/` |
|---|---|---|
| Windows x64 (MinGW, local) | `.\scripts\build-windows.ps1` | `CoreCode/` and `CoreCode-<version>-windows-x64.zip` |
| Windows x64 / ARM64 (MSVC, as in CI) | `.\scripts\build-windows-msvc.ps1 -Arch x64\|arm64 -QtDir ...` | `CoreCode-<arch>/` and `CoreCode-<version>-windows-<arch>.zip` |
| Microsoft Store | `.\scripts\build-store.ps1` (or `-Arch arm64 -FromDir dist\CoreCode-arm64`) | `dist-store/CoreCode_<version>_<arch>.msix` and `.msixupload` |
| Linux x64 / ARM64 | `scripts/build-linux.sh` | `CoreCode-<version>-linux-<arch>.tar.gz` and an AppImage (with `linuxdeploy` + `linuxdeploy-plugin-qt` in `PATH`) |
| macOS | `scripts/build-macos.sh` | `Core Code.app` and `CoreCode-<version>-macos-<arch>.dmg` |

The version is `CORECODE_VERSION` in `CMakeLists.txt`; scripts take `-Version` / the `CORECODE_VERSION`
environment variable to override it.

**QScintilla.** If no QScintilla for Qt 6 is found, CMake downloads its sources and builds it as part of
the project (`cmake/QScintillaBundled.cmake`); `-DCORECODE_BUNDLED_QSCINTILLA=ON` forces that, and
`-DQSCINTILLA_SOURCE_DIR=<unpacked QScintilla sources>` avoids the download.

**Windows (MinGW).** The script expects Qt from the Qt Online Installer (`C:\Qt\6.11.1\mingw_64`, MinGW and
CMake in `C:\Qt\Tools`), QScintilla and libssh2 installed into the Qt folder, and OpenSSL from MSYS2
(`pacman -S mingw-w64-x86_64-openssl`). Override with `-QtDir`, `-QtTools` and `-OpenSslDir`.

**Windows (MSVC, x64 and ARM64).** Needs Visual Studio 2022 with C++ tools (the script sets up the
environment itself), vcpkg (`VCPKG_ROOT`; it installs libssh2 and OpenSSL for the target) and Qt for MSVC.
Qt has no MinGW build for ARM64, so ARM64 uses MSVC: on an x64 PC it is cross-compiled with
`-QtDir <Qt>\msvc2022_arm64 -QtHostDir <Qt>\msvc2022_64`. The MSVC runtime is copied next to the exe.

**Microsoft Store.** Needs the Windows 10/11 SDK (makeappx, makepri, signtool).
1. In Partner Center, reserve the app name and copy *Package/Identity/Name*, *Publisher* and
   *PublisherDisplayName* from *App management → App identity* into `packaging/msix/store.config.json`.
2. Run `.\scripts\build-store.ps1` (or take the `.msixupload` files from a CI release) and upload them;
   x64 and ARM64 packages can be uploaded together in one submission.
3. To try the package locally first: `.\scripts\build-store.ps1 -Sign -Install` signs it with a test
   certificate (asks once for administrator rights to trust it) and installs it. `-Wack` runs the
   Windows App Certification Kit.

The package declares `runFullTrust` and `allowElevation` (for administrator terminals); the Store
asks you to justify both restricted capabilities when you submit. The execution alias `corecode`
lets you start the app from any terminal.

**Linux.** Dependencies on Ubuntu 24.04:

```sh
sudo apt install build-essential cmake ninja-build qt6-base-dev qt6-base-dev-tools \
     libqscintilla2-qt6-dev libssh2-1-dev libssl-dev
```

`cmake --install` puts `corecode`, the desktop file and the icons under the prefix.

**macOS.** `brew install cmake ninja qt qscintilla2 libssh2 openssl@3`. The app is signed ad hoc;
for distribution set `CODESIGN_IDENTITY` to your Developer ID (the script then signs with the hardened runtime
and a timestamp) and, to notarize and staple the dmg, `NOTARY_APPLE_ID`, `NOTARY_TEAM_ID` and `NOTARY_PASSWORD`
(an app-specific password).

**CI and releases.** `.github/workflows/build.yml` builds every package on each push and pull
request and attaches them to the run as artifacts: Linux x64 and ARM64 (tar.gz + AppImage), macOS ARM64 and
Intel x64 (dmg), Windows x64 and ARM64 (zip + Store `.msixupload`).

Signing is optional and turns on when these repository secrets exist (Settings → Secrets and variables →
Actions); without them the packages are built as before:

| Secret | Used for |
|---|---|
| `WINDOWS_CERT_PFX_BASE64`, `WINDOWS_CERT_PASSWORD` | Authenticode signature of `SshEditor.exe` (base64 of a code-signing `.pfx`) |
| `MACOS_CERT_P12_BASE64`, `MACOS_CERT_PASSWORD`, `MACOS_SIGN_IDENTITY` | Developer ID signature of the app and dmg |
| `APPLE_ID`, `APPLE_TEAM_ID`, `APPLE_APP_PASSWORD` | notarization of the dmg |

The Store package needs no signature (the Store signs it). To publish a release, push a version tag:

```sh
git tag v1.2.0
git push origin v1.2.0
```

`.github/workflows/release.yml` then builds everything with version 1.2.0 and creates a GitHub Release
with all packages and `SHA256SUMS.txt` (or adds them to the release if it already exists). It can also be
started by hand from the Actions tab with a tag name.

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
    backendproxy.*      The window's connection: every call runs in an I/O thread, the UI keeps working, Cancel
    connecttask.*       Connecting by profile in a background thread: stages, cancel, hand-over to the UI thread
    secretstore.*       Passwords: Windows Credential Manager / QtKeychain
    uizoom.*            Zoom of window parts, interface font size, cursor settings (accessibility)
    textcodec.*         Text encodings: detection, BOM, decoding/encoding (single-byte tables in textcodectables.h)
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
    findbar.*           Find / replace bar of the text editor
    textdiff.*, diffdialog.*   Line diff and the "compare with server" window

  tools/
    toolview.h          ToolHost (what a tool can ask the app) and ToolView (a tab without a file)
    toolregistry.*      Tools: id, title, placement (tab or bottom panel), shortcut, multi-instance
    gitclient.*, gitview.*        Git: commands, the Git tab (Changes | History)
    gitchangesview.*    Working copy: stage, commit, branches, pull / push
    terminalview.*, shellsessions.cpp   Terminal tab and the SSH shell session
    commandview.*       Run Command
    findinfilesview.*   Find in Files

  ai/
    aiclient.*          Streaming client: Anthropic Messages and OpenAI Chat Completions (from Explorer 2)
    aitools.*           Tools the assistant can call; AiHost is what it may ask of the editor
    aichatpage.*        Chat UI: messages, confirmations, attachments, history (from Explorer 2)
    aisettingsdialog.*  Provider, key, model, permissions
    mcpclient.*         MCP client (stdio and Streamable HTTP, JSON-RPC) and McpManager for all servers
    mcpsettingsdialog.* MCP server list, editor, import from Claude Desktop / Claude Code / Cursor
    mcpserver.*         Our MCP server for external clients (Streamable HTTP + `--mcp` stdio bridge, from Explorer 2)

  terminal/             Terminal emulator and ConPTY/forkpty process, taken from the Explorer 2 project
    ptyprocess.*        PtyProcess, elevated helper over named pipes
    terminalwidget.*    VT100/xterm emulator widget

  widgets/
    filetreepanel.*     File tree of the current connection
    sidepanel.*         Right panel with tabs (Claude, Git); pages are created when first shown
    connectionindicator.*  Connection status dot in the status bar (connected, connecting, lost)
    accessibilitydialog.*  First-run and View menu setup: language, theme, text sizes, cursor
    tour.*              First-run tour: dims the window and points at one part per step
    pane.*, workspace.*, workspacedock.*   Panes, workspaces, workspace tiles
    bottompanel.*, chatpanel.*

resources/       logo (SVG + PNG sizes), resources.qrc
themes/          light.ini, dark.ini, hc-dark.ini, hc-light.ini
translations/    ssheditor_<code>.ts / .qm for 67 languages (the app), qtbase_ru.qm (Qt's own buttons and dialogs)
packaging/       windows (app.ico, app.rc.in), macos (corecode.icns), linux (corecode.desktop),
                 msix (manifest template, store.config.json, tile assets)
scripts/         build-windows.ps1, build-store.ps1, build-linux.sh, build-macos.sh
docs/screenshots/ README images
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

- Git has no merge-conflict editor: conflicted files are listed and can be opened, edited and staged as resolved.
- A command that prints nothing for 60 seconds is stopped (a `git push` with progress output can run longer).
- Unsaved changes are not kept between runs: closing asks to save them, and the session reopens the saved files.
- Plugins are compiled in; there is no runtime plugin loading.
- The connection form in `ProfileEditorDialog` is written by hand per type, not generated from a schema.

## Roadmap

1. ~~Foundation: worker threads, capability interfaces, tool tabs, bottom panel, secret storage~~
2. ~~Git history browser~~
3. ~~Terminal~~
4. ~~LLM chat (Anthropic and OpenAI-compatible providers) in the right sidebar~~
5. ~~MCP client, so the chat can use tools~~
6. ~~Git write operations, workspace persistence~~
