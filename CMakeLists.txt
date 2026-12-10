cmake_minimum_required(VERSION 3.16)
project(SshEditor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

# QScintilla (Qt6 build).
find_path(QSCINTILLA_INCLUDE_DIR Qsci/qsciscintilla.h)
find_library(QSCINTILLA_LIBRARY NAMES qscintilla2_qt6 qscintilla2)
if(NOT QSCINTILLA_INCLUDE_DIR OR NOT QSCINTILLA_LIBRARY)
    message(FATAL_ERROR "QScintilla не найдена. Установите пакет qscintilla2 (Qt6) или укажите QSCINTILLA_INCLUDE_DIR / QSCINTILLA_LIBRARY вручную.")
endif()

# libssh2
find_path(LIBSSH2_INCLUDE_DIR libssh2.h)
find_library(LIBSSH2_LIBRARY NAMES ssh2 libssh2)
if(NOT LIBSSH2_INCLUDE_DIR OR NOT LIBSSH2_LIBRARY)
    message(FATAL_ERROR "libssh2 не найдена. Установите libssh2-dev (Linux) / libssh2 (vcpkg на Windows/Mac).")
endif()

# OpenSSL — нужен и для libssh2 (crypto backend), и для нативного разбора .ppk ключей.
# На Linux обычно ставится пакетом libssl-dev, на macOS — brew install openssl,
# на Windows проще всего через MSYS2 (pacman -S mingw-w64-x86_64-openssl) с
# -DOPENSSL_ROOT_DIR=C:/msys64/mingw64.
find_package(OpenSSL)
if(NOT OpenSSL_FOUND)
    message(FATAL_ERROR "OpenSSL не найден. См. комментарий выше для вашей платформы, "
                         "либо передайте -DOPENSSL_ROOT_DIR=<путь> в конфигурацию CMake.")
endif()

add_executable(SshEditor
    src/main.cpp
    src/mainwindow.h
    src/mainwindow.cpp

    src/core/theme.h
    src/core/thememanager.h
    src/core/thememanager.cpp
    src/core/languages.h
    src/core/filebackend.h
    src/core/backendregistry.h
    src/core/backendregistry.cpp
    src/core/commandexecutor.h
    src/core/shellsession.h
    src/core/backendworker.h
    src/core/backendworker.cpp
    src/core/secretstore.h
    src/core/secretstore.cpp

    src/tools/toolview.h
    src/tools/toolregistry.h
    src/tools/toolregistry.cpp
    src/tools/commandview.h
    src/tools/commandview.cpp
    src/tools/gitclient.h
    src/tools/gitclient.cpp
    src/tools/gitview.h
    src/tools/gitview.cpp
    src/tools/shellsessions.cpp
    src/tools/terminalview.h
    src/tools/terminalview.cpp

    src/terminal/termcompat.h
    src/terminal/pty.h
    src/terminal/pty.cpp
    src/terminal/terminalwidget.h
    src/terminal/terminalwidget.cpp

    src/backends/localbackend.h
    src/backends/localbackend.cpp
    src/backends/sshmanager.h
    src/backends/sshmanager.cpp
    src/backends/ftpbackend.h
    src/backends/ftpbackend.cpp

    src/connections/connectionprofile.h
    src/connections/connectionprofile.cpp
    src/connections/connectionmanager.h
    src/connections/connectionmanager.cpp
    src/connections/profileeditordialog.h
    src/connections/profileeditordialog.cpp

    src/documents/documentview.h
    src/documents/viewerregistry.h
    src/documents/viewerregistry.cpp
    src/documents/texteditorview.h
    src/documents/texteditorview.cpp
    src/documents/imageview.h
    src/documents/imageview.cpp
    src/documents/hexview.h
    src/documents/hexview.cpp

    src/widgets/filetreepanel.h
    src/widgets/filetreepanel.cpp

    src/widgets/pane.h
    src/widgets/pane.cpp
    src/widgets/workspace.h
    src/widgets/workspace.cpp
    src/widgets/workspacedock.h
    src/widgets/workspacedock.cpp
    src/widgets/chatpanel.h
    src/widgets/chatpanel.cpp
    src/widgets/bottompanel.h
    src/widgets/bottompanel.cpp
)

# Плоский список include-путей — так #include "filebackend.h" работает из
# любого модуля без относительных "../core/..." путей.
target_include_directories(SshEditor PRIVATE
    ${QSCINTILLA_INCLUDE_DIR}
    ${LIBSSH2_INCLUDE_DIR}
    src
    src/core
    src/backends
    src/connections
    src/documents
    src/widgets
    src/tools
    src/terminal
)

target_link_libraries(SshEditor PRIVATE
    Qt6::Widgets
    Qt6::Network
    ${QSCINTILLA_LIBRARY}
    ${LIBSSH2_LIBRARY}
    OpenSSL::SSL
    OpenSSL::Crypto
)

if(UNIX AND NOT APPLE)
    target_link_libraries(SshEditor PRIVATE pthread util)
endif()

if(WIN32)
    target_link_libraries(SshEditor PRIVATE ws2_32 advapi32)
endif()

# Хранилище секретов: на Windows — Credential Manager (без доп. библиотек);
# на других системах — QtKeychain, если установлен.
if(NOT WIN32)
    find_package(Qt6Keychain CONFIG QUIET)
    if(Qt6Keychain_FOUND)
        target_compile_definitions(SshEditor PRIVATE HAVE_QTKEYCHAIN)
        target_link_libraries(SshEditor PRIVATE Qt6Keychain::Qt6Keychain)
    endif()
endif()
