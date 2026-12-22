#!/usr/bin/env bash
# Release build of Core Code for macOS: "Core Code.app" and a .dmg in dist/.
#
# Dependencies (Homebrew):
#   brew install cmake ninja qt qscintilla2 libssh2 openssl@3
#
# Signing: by default the app is signed ad hoc (runs on this Mac). For distribution set
#   CODESIGN_IDENTITY="Developer ID Application: ..." (hardened runtime + timestamp), and to notarize
#   the dmg also NOTARY_APPLE_ID, NOTARY_TEAM_ID and NOTARY_PASSWORD (an app-specific password).
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"

version="${CORECODE_VERSION:-$(sed -n 's/^set(CORECODE_VERSION "\([0-9.]*\)".*/\1/p' CMakeLists.txt)}"
build="$root/build-macos"
brew_prefix() { brew --prefix "$1" 2>/dev/null || true; }
qt=$(brew_prefix qt)
prefix="$qt;$(brew_prefix qscintilla2);$(brew_prefix libssh2)"

echo "==> Release build $version"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCORECODE_VERSION=$version" \
    "-DCMAKE_PREFIX_PATH=$prefix" "-DOPENSSL_ROOT_DIR=$(brew_prefix openssl@3)" ${CMAKE_ARGS:-}
cmake --build "$build"

app="$build/Core Code.app"
[ -d "$app" ] || { echo "No $app" >&2; exit 1; }

echo "==> Bundle Qt, QScintilla, libssh2 and OpenSSL"
macdeployqt="${MACDEPLOYQT:-$qt/bin/macdeployqt}"
"$macdeployqt" "$app" -always-overwrite

echo "==> Sign"
identity="${CODESIGN_IDENTITY:--}"
if [ "$identity" = "-" ]; then
    codesign --force --deep --sign - "$app"
else
    # Developer ID: hardened runtime and a secure timestamp are required for notarization
    codesign --force --deep --options runtime --timestamp --sign "$identity" "$app"
    codesign --verify --deep --strict --verbose=2 "$app"
fi

echo "==> DMG"
mkdir -p dist
dmg="$root/dist/CoreCode-$version-macos-$(uname -m).dmg"
rm -f "$dmg"
hdiutil create -volname "Core Code" -srcfolder "$app" -ov -format UDZO "$dmg"
if [ "$identity" != "-" ]; then
    codesign --force --timestamp --sign "$identity" "$dmg"
    if [ -n "${NOTARY_APPLE_ID:-}" ] && [ -n "${NOTARY_TEAM_ID:-}" ] && [ -n "${NOTARY_PASSWORD:-}" ]; then
        echo "==> Notarize"
        xcrun notarytool submit "$dmg" --apple-id "$NOTARY_APPLE_ID" --team-id "$NOTARY_TEAM_ID" \
            --password "$NOTARY_PASSWORD" --wait
        xcrun stapler staple "$dmg"
    fi
fi
echo "DMG: $dmg"
