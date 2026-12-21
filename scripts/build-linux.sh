#!/usr/bin/env bash
# Release build of Core Code for Linux.
#   dist/CoreCode-<version>-linux-<arch>.tar.gz  — always (install tree: usr/bin, desktop file, icons)
#   dist/CoreCode-<version>-<arch>.AppImage      — if linuxdeploy and linuxdeploy-plugin-qt are in PATH
#
# Dependencies (Ubuntu 24.04 / Debian 13):
#   sudo apt install build-essential cmake ninja-build qt6-base-dev qt6-base-dev-tools \
#        libqscintilla2-qt6-dev libssh2-1-dev libssl-dev
# Fedora:
#   sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel qscintilla-qt6-devel libssh2-devel openssl-devel
#
# Optional: QtKeychain for Qt 6 (qtkeychain-qt6-dev) to keep passwords in the system keyring.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"

version="${CORECODE_VERSION:-$(sed -n 's/^set(CORECODE_VERSION "\([0-9.]*\)".*/\1/p' CMakeLists.txt)}"
arch=$(uname -m)
build="$root/build-linux"
appdir="$root/dist/AppDir"

echo "==> Release build $version"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCORECODE_VERSION=$version" -DCMAKE_INSTALL_PREFIX=/usr ${CMAKE_ARGS:-}
cmake --build "$build"

echo "==> Install tree"
rm -rf "$appdir"
DESTDIR="$appdir" cmake --install "$build"
tarball="$root/dist/CoreCode-$version-linux-$arch.tar.gz"
tar -C "$appdir" -czf "$tarball" usr
echo "Archive: $tarball"

if command -v linuxdeploy >/dev/null && command -v linuxdeploy-plugin-qt >/dev/null; then
    echo "==> AppImage"
    export QMAKE="${QMAKE:-$(command -v qmake6 || command -v qmake)}"
    (cd "$root/dist" && VERSION="$version" linuxdeploy --appdir "$appdir" \
        --desktop-file "$appdir/usr/share/applications/corecode.desktop" \
        --icon-file "$root/resources/icons/corecode-256.png" --icon-filename corecode \
        --plugin qt --output appimage)
    appimage="$root/dist/CoreCode-$version-linux-$arch.AppImage"
    for f in "$root"/dist/*.AppImage; do
        [ "$f" = "$appimage" ] || mv -f "$f" "$appimage"
    done
    echo "AppImage: $appimage"
else
    echo "(linuxdeploy + linuxdeploy-plugin-qt not found: skipping the AppImage)"
fi
