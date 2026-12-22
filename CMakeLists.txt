cmake_minimum_required(VERSION 3.24)
# Цель и exe по-прежнему называются SshEditor (Windows): на это имя настроены
# внешние программы (FileZilla), а настройки хранятся под старым именем.
# На Linux/macOS программа собирается как corecode / Core Code.app.
# Версия программы; релизная сборка из CI передаёт -DCORECODE_VERSION=<тег>
set(CORECODE_VERSION "1.0.0" CACHE STRING "Core Code version (x.y.z)")
project(SshEditor VERSION ${CORECODE_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network PrintSupport)

# QScintilla (Qt6 build). Сначала ищем готовую — рядом с Qt и в системных путях
# (Ubuntu: /usr/include/<arch>/qt6/Qsci, Homebrew: $(brew --prefix)/include/Qsci).
# Не нашлась или CORECODE_BUNDLED_QSCINTILLA=ON — собираем из исходников
# (cmake/QScintillaBundled.cmake). CI всегда использует встроенную сборку.
option(CORECODE_BUNDLED_QSCINTILLA "Build QScintilla from source as part of this project" OFF)
if(NOT CORECODE_BUNDLED_QSCINTILLA)
    get_filename_component(_qt_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
    find_path(QSCINTILLA_INCLUDE_DIR Qsci/qsciscintilla.h
        HINTS "${_qt_prefix}/include"
        PATH_SUFFIXES qt6 x86_64-linux-gnu/qt6 aarch64-linux-gnu/qt6)
    find_library(QSCINTILLA_LIBRARY NAMES qscintilla2_qt6 qscintilla2
        HINTS "${_qt_prefix}/lib")
endif()
if(CORECODE_BUNDLED_QSCINTILLA OR NOT QSCINTILLA_INCLUDE_DIR OR NOT QSCINTILLA_LIBRARY)
    if(NOT CORECODE_BUNDLED_QSCINTILLA)
        message(STATUS "QScintilla for Qt 6 not found: building it from source")
    endif()
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/QScintillaBundled.cmake)
    set(QSCINTILLA_INCLUDE_DIR "")
    set(QSCINTILLA_LIBRARY qscintilla2_bundled)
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
    resources/resources.qrc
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
    src/core/textcodec.h
    src/core/uizoom.h
    src/core/connecttask.h
    src/core/backendproxy.h
    src/core/backendproxy.cpp
    src/core/connecttask.cpp
    src/core/uizoom.cpp
    src/core/textcodec.cpp
    src/core/textcodectables.h

    src/tools/toolview.h
    src/tools/toolregistry.h
    src/tools/toolregistry.cpp
    src/tools/commandview.h
    src/tools/commandview.cpp
    src/tools/findinfilesview.h
    src/tools/diffhighlighter.h
    src/tools/gitchangesview.h
    src/tools/gitchangesview.cpp
    src/tools/findinfilesview.cpp
    src/tools/gitclient.h
    src/tools/gitclient.cpp
    src/tools/gitview.h
    src/tools/gitview.cpp
    src/tools/shellsessions.cpp
    src/tools/terminalview.h
    src/tools/terminalview.cpp

    src/ai/aiclient.h
    src/ai/aiclient.cpp
    src/ai/aitools.h
    src/ai/aitools.cpp
    src/ai/aichatpage.h
    src/ai/aichatpage.cpp
    src/ai/aisettingsdialog.h
    src/ai/aisettingsdialog.cpp
    src/ai/mcpclient.h
    src/ai/mcpclient.cpp
    src/ai/mcpsettingsdialog.h
    src/ai/mcpsettingsdialog.cpp
    src/ai/mcpserver.h
    src/ai/mcpserver.cpp

    src/terminal/termcompat.h
    src/terminal/ptyprocess.h
    src/terminal/ptyprocess.cpp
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
    src/documents/findbar.h
    src/documents/textdiff.h
    src/documents/textdiff.cpp
    src/documents/diffdialog.h
    src/documents/diffdialog.cpp
    src/documents/findbar.cpp
    src/documents/imageview.h
    src/documents/imageview.cpp
    src/documents/hexview.h
    src/documents/hexview.cpp

    src/widgets/filetreepanel.h
    src/widgets/filetreepanel.cpp
    src/widgets/accessibilitydialog.h
    src/widgets/connectionindicator.h
    src/widgets/sidepanel.h
    src/widgets/tour.h
    src/widgets/tour.cpp
    src/widgets/sidepanel.cpp
    src/widgets/connectionindicator.cpp
    src/widgets/accessibilitydialog.cpp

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
    src/ai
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

target_compile_definitions(SshEditor PRIVATE CORECODE_VERSION="${PROJECT_VERSION}")

# ---------------------------------------------------------------- Windows
if(WIN32)
    # Без консольного окна; значок и версия в свойствах exe
    set_target_properties(SshEditor PROPERTIES WIN32_EXECUTABLE ON)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/app.rc.in
                   ${CMAKE_CURRENT_BINARY_DIR}/app.rc @ONLY)
    target_sources(SshEditor PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/app.rc)

    # libssh2 и OpenSSL рядом с exe — чтобы программа запускалась и из Qt
    # Creator, и из папки сборки (без них Windows пишет только «terminated abnormally»)
    get_filename_component(_ssh2_dir "${LIBSSH2_LIBRARY}" DIRECTORY)
    set(_dll_dirs "${CMAKE_CURRENT_SOURCE_DIR}/libs" "${_ssh2_dir}/../bin" "${_ssh2_dir}"
                  "C:/msys64/mingw64/bin" "C:/msys64/ucrt64/bin")
    if(OPENSSL_ROOT_DIR)
        list(PREPEND _dll_dirs "${OPENSSL_ROOT_DIR}/bin")
    endif()
    set(_dlls)
    set(_dll_names)
    foreach(_d IN LISTS _dll_dirs)
        file(GLOB _found "${_d}/libssh2*.dll" "${_d}/libcrypto-3*.dll" "${_d}/libssl-3*.dll" "${_d}/zlib1.dll")
        foreach(_f IN LISTS _found)
            get_filename_component(_n "${_f}" NAME)
            if(NOT _n IN_LIST _dll_names)
                list(APPEND _dll_names "${_n}")
                list(APPEND _dlls "${_f}")
            endif()
        endforeach()
    endforeach()
    if(_dlls)
        message(STATUS "DLLs copied next to the exe: ${_dll_names}")
        add_custom_command(TARGET SshEditor POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_dlls} "$<TARGET_FILE_DIR:SshEditor>")
    endif()
    install(TARGETS SshEditor RUNTIME DESTINATION .)
    if(_dlls)
        install(FILES ${_dlls} DESTINATION .)
    endif()
    install(DIRECTORY themes translations DESTINATION . PATTERN "*.ts" EXCLUDE)

# ---------------------------------------------------------------- macOS
elseif(APPLE)
    set(_icns "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/corecode.icns")
    set_source_files_properties(${_icns} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(SshEditor PRIVATE ${_icns})
    set_target_properties(SshEditor PROPERTIES
        OUTPUT_NAME "Core Code"
        MACOSX_BUNDLE ON
        MACOSX_BUNDLE_BUNDLE_NAME "Core Code"
        MACOSX_BUNDLE_GUI_IDENTIFIER "dev.corecode.editor"
        MACOSX_BUNDLE_ICON_FILE corecode.icns
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
    install(TARGETS SshEditor BUNDLE DESTINATION .)

# ---------------------------------------------------------------- Linux
else()
    include(GNUInstallDirs)
    set_target_properties(SshEditor PROPERTIES OUTPUT_NAME corecode)
    install(TARGETS SshEditor RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/linux/corecode.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES resources/icons/corecode.svg
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    foreach(_s 16 24 32 48 64 128 256 512)
        install(FILES resources/icons/corecode-${_s}.png
                DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${_s}x${_s}/apps RENAME corecode.png)
    endforeach()
endif()

# ---------------------------------------------------------------- компилятор
if(WIN32)
    target_compile_definitions(SshEditor PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC)
    # Исходники в UTF-8 (русские строки и комментарии)
    target_compile_options(SshEditor PRIVATE /utf-8 /W3)
endif()
