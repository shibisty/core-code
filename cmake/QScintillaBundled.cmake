# QScintilla, собранная из исходников как статическая библиотека прямо в этом
# проекте. Нужна там, где готовой QScintilla для Qt 6 нет (Windows MSVC/ARM64,
# macOS, CI) — тогда не надо собирать её отдельно через qmake.
#
# Исходники: QSCINTILLA_SOURCE_DIR (распакованный QScintilla_src-x.y.z), иначе
# архив скачивается с riverbankcomputing.com (FetchContent).
# Результат: цель qscintilla2_bundled.

set(QSCINTILLA_BUNDLED_VERSION "2.14.1" CACHE STRING "QScintilla version to download")
set(QSCINTILLA_SOURCE_DIR "" CACHE PATH "Unpacked QScintilla sources (skip the download)")

if(QSCINTILLA_SOURCE_DIR)
    set(_qsci "${QSCINTILLA_SOURCE_DIR}")
else()
    include(FetchContent)
    FetchContent_Declare(qscintilla_src
        URL "https://www.riverbankcomputing.com/static/Downloads/QScintilla/${QSCINTILLA_BUNDLED_VERSION}/QScintilla_src-${QSCINTILLA_BUNDLED_VERSION}.tar.gz"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    # В архиве нет CMakeLists.txt — MakeAvailable только скачивает и распаковывает
    FetchContent_MakeAvailable(qscintilla_src)
    set(_qsci "${qscintilla_src_SOURCE_DIR}")
endif()

if(NOT EXISTS "${_qsci}/src/Qsci/qsciscintilla.h")
    message(FATAL_ERROR "QScintilla sources not found in ${_qsci} (expected src/Qsci/qsciscintilla.h)")
endif()

file(GLOB _qsci_sources
    "${_qsci}/src/*.cpp"
    "${_qsci}/scintilla/src/*.cpp"
    "${_qsci}/scintilla/lexlib/*.cpp"
    "${_qsci}/scintilla/lexers/*.cpp")
file(GLOB _qsci_headers "${_qsci}/src/Qsci/*.h" "${_qsci}/src/*.h")

add_library(qscintilla2_bundled STATIC ${_qsci_sources} ${_qsci_headers})
set_target_properties(qscintilla2_bundled PROPERTIES AUTOMOC ON AUTOUIC OFF AUTORCC OFF)
target_include_directories(qscintilla2_bundled
    PUBLIC "${_qsci}/src"
    PRIVATE "${_qsci}/scintilla/include" "${_qsci}/scintilla/lexlib" "${_qsci}/scintilla/src")
# Как в qscintilla.pro; без QSCINTILLA_DLL/MAKE_DLL — статическая сборка
target_compile_definitions(qscintilla2_bundled PRIVATE SCINTILLA_QT SCI_LEXER INCLUDE_DEPRECATED_FEATURES)
target_link_libraries(qscintilla2_bundled PUBLIC Qt6::Widgets Qt6::PrintSupport)
if(MSVC)
    target_compile_options(qscintilla2_bundled PRIVATE /W0 /utf-8)
else()
    target_compile_options(qscintilla2_bundled PRIVATE -w)
endif()
message(STATUS "QScintilla: bundled static build from ${_qsci}")
