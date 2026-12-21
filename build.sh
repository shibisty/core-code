#!/usr/bin/env bash
# Quick build of Core Code on Linux and macOS.
#
#   ./build.sh            release build into build/release
#   ./build.sh run        build, then start the app
#   ./build.sh debug      debug build into build/debug
#   ./build.sh package    release packages into dist/ (Linux: tar.gz + AppImage, macOS: .dmg)
#   ./build.sh clean      remove build/release, build/debug and dist/
#
# Extra CMake options: CMAKE_ARGS="-DCORECODE_BUNDLED_QSCINTILLA=ON" ./build.sh
# Dependencies: see "Building and packaging" in README.md.
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
cd "$root"

mode="${1:-release}"
os="$(uname -s)"

case "$mode" in
package)
    if [ "$os" = "Darwin" ]; then exec bash scripts/build-macos.sh; else exec bash scripts/build-linux.sh; fi ;;
clean)
    rm -rf build/release build/debug dist
    echo "Cleaned."; exit 0 ;;
release|run) type=Release; dir=build/release ;;
debug) type=Debug; dir=build/debug ;;
*) sed -n '2,12p' "$0"; exit 1 ;;
esac

args=(-S . -B "$dir" "-DCMAKE_BUILD_TYPE=$type")
command -v ninja >/dev/null && args+=(-G Ninja)
if [ "$os" = "Darwin" ] && command -v brew >/dev/null; then
    p() { brew --prefix "$1" 2>/dev/null || true; }
    args+=("-DCMAKE_PREFIX_PATH=$(p qt);$(p qscintilla2);$(p libssh2)" "-DOPENSSL_ROOT_DIR=$(p openssl@3)")
fi

echo "==> Configure ($type)"
# shellcheck disable=SC2086
cmake "${args[@]}" ${CMAKE_ARGS:-}
echo "==> Build"
cmake --build "$dir" --parallel

if [ "$os" = "Darwin" ]; then app="$dir/Core Code.app"; bin="$app/Contents/MacOS/Core Code"; else bin="$dir/corecode"; fi
echo "==> Done: $bin"
if [ "$mode" = "run" ]; then
    if [ "$os" = "Darwin" ]; then open "$app"; else exec "$bin"; fi
fi
