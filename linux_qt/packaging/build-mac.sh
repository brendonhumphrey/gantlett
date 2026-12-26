#!/bin/bash
# Builds Gantlett for older Macs: this port as a Mac app, for macOS 13 and later on Intel and
# Apple silicon, in a disk image with its MCP server inside. (The app for macOS 27 is the
# SwiftUI one, built by packaging/build-mac.sh at the repository's root.)
#
#   packaging/build-mac.sh                       signed for this Mac only, to try it out
#   SIGN_IDENTITY="Developer ID Application" packaging/build-mac.sh      signed to give out
#
# One to give out is notarised by Apple too, when it's told how to sign in, by either:
#   NOTARY_PROFILE                               a profile kept by `notarytool store-credentials`
#   NOTARY_KEY, NOTARY_KEY_ID, NOTARY_ISSUER     an App Store Connect API key's file and its IDs
#
# Needs Xcode, CMake, Ninja, and the Qt Company's own Qt for macOS (qtbase and qtsvg), which is
# built for both kinds of Mac. QT_DIR says where it is. Homebrew's Qt won't do: it's built for
# the Mac it's on. Everything lands in build-mac/.
set -euo pipefail

PORT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
WORK=${GANTLETT_MAC_WORK:-$PORT/build-mac}
QT=${QT_DIR:-$HOME/Qt/6.11.1/macos}
IDENTITY=${SIGN_IDENTITY:--}
MACOS=13.0   # the oldest this Qt runs on
[ ! -d "$HOME/Qt/buildtools/bin" ] || PATH=$HOME/Qt/buildtools/bin:$PATH

say() { printf '\n== %s\n' "$*"; }
die() { echo "error: $*" >&2; exit 1; }

[ -x "$QT/bin/macdeployqt" ] || die "there's no Qt for macOS at $QT (set QT_DIR)"
[ "$(lipo -archs "$QT/lib/QtCore.framework/QtCore" | wc -w)" -eq 2 ] || die "the Qt at $QT isn't built for both Intel and Apple silicon"

notary=()
if [ -n "${NOTARY_PROFILE:-}" ]; then
    notary=(--keychain-profile "$NOTARY_PROFILE")
elif [ -n "${NOTARY_KEY:-}" ]; then
    notary=(--key "$NOTARY_KEY" --key-id "${NOTARY_KEY_ID:?}" --issuer "${NOTARY_ISSUER:?}")
fi
[ "$IDENTITY" != - ] || notary=()   # Apple only notarises what a Developer ID signed

sign() { # file, then any more of codesign's options
    local file=$1 stamp=--timestamp; shift
    [ "$IDENTITY" != - ] || stamp=--timestamp=none
    codesign --force --sign "$IDENTITY" $stamp --options runtime "$@" "$file" 2>&1 | grep -v 'replacing existing signature' || true
    codesign --verify --strict "$file" || die "$(basename "$file") wasn't signed"
}

notarise() { # what to send
    local answer id
    answer=$(xcrun notarytool submit "$1" "${notary[@]}" --wait --output-format json) || { echo "$answer"; die "notarising failed"; }
    id=$(plutil -extract id raw -o - - <<< "$answer")
    if [ "$(plutil -extract status raw -o - - <<< "$answer")" != Accepted ]; then
        xcrun notarytool log "$id" "${notary[@]}" || true
        die "Apple didn't accept $(basename "$1")"
    fi
}

mkdir -p "$WORK"
say "Building"
cmake -S "$PORT" -B "$WORK/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=$MACOS "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build "$WORK/build"

say "Testing"
QT_QPA_PLATFORM=offscreen ctest --test-dir "$WORK/build" --output-on-failure -j 5

say "Assembling"
rm -rf "$WORK/image"
mkdir -p "$WORK/image"
APP=$WORK/image/Gantlett.app
ditto "$WORK/build/Gantlett.app" "$APP"
# Beside the app rather than in Helpers, since that's where Qt looks for the bundle's plugins from.
cp "$WORK/build/gantlett-mcp" "$APP/Contents/MacOS/"
"$QT/bin/macdeployqt" "$APP" "-executable=$APP/Contents/MacOS/gantlett-mcp" -codesign=- > "$WORK/macdeployqt.log" 2>&1 \
    || { tail -20 "$WORK/macdeployqt.log"; die "macdeployqt failed"; }
# What the MCP server runs on, so it never shows in the Dock.
cp "$QT/plugins/platforms/libqoffscreen.dylib" "$APP/Contents/PlugIns/platforms/"
install_name_tool -add_rpath @loader_path/../../Frameworks "$APP/Contents/PlugIns/platforms/libqoffscreen.dylib" 2>/dev/null
# It would want an OpenSSL, which a Mac hasn't got. The system's own TLS does the work.
rm -f "$APP/Contents/PlugIns/tls/libqopensslbackend.dylib"
mkdir -p "$APP/Contents/Resources/licenses"
cp "$PORT/../LICENSE" "$PORT/../NOTICE" "$APP/Contents/Resources/"
cp "$PORT/packaging/THIRD-PARTY-mac.md" "$PORT"/packaging/licenses/*.txt "$APP/Contents/Resources/licenses/"
"$QT/bin/qmake" -query QT_VERSION > "$APP/Contents/Resources/licenses/qt-version"

say "Signing"
allowed=()
if [ "$IDENTITY" = - ]; then
    # Signed by nobody, the app and Qt can't be told to be the same maker's, so it has to be
    # allowed to load libraries that aren't.
    printf '%s' '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>com.apple.security.cs.disable-library-validation</key><true/></dict></plist>' \
        > "$WORK/entitlements.plist"
    allowed=(--entitlements "$WORK/entitlements.plist")
fi
# From the inside out, since each signature covers what's within it.
while IFS= read -r library; do sign "$library"; done < <(find "$APP/Contents/PlugIns" "$APP/Contents/Frameworks" -type f -name '*.dylib')
for framework in "$APP"/Contents/Frameworks/*.framework; do sign "$framework"; done
sign "$APP/Contents/MacOS/gantlett-mcp" ${allowed[@]+"${allowed[@]}"}
sign "$APP" ${allowed[@]+"${allowed[@]}"}

say "Checking the app"
VERSION=$(plutil -extract CFBundleShortVersionString raw "$APP/Contents/Info.plist")
codesign --verify --deep --strict "$APP"
while IFS= read -r binary; do
    file -b "$binary" | grep -q Mach-O || continue
    for arch in arm64 x86_64; do
        oldest=$(vtool -arch $arch -show-build "$binary" 2>/dev/null | awk '$1 == "minos" || $1 == "version" { print $2; exit }')
        [ -n "$oldest" ] || die "$(basename "$binary") isn't built for $arch"
        [ "${oldest%%.*}" -le "${MACOS%%.*}" ] || die "$(basename "$binary") needs macOS $oldest"
    done
    # Nothing may come from this Mac: only the system, or the bundle.
    if otool -L "$binary" | awk '/^\t/ { print $1 }' | grep -vE '^(/usr/lib/|/System/Library/|@rpath/|@executable_path/|@loader_path/)'; then
        die "$(basename "$binary") uses a library that isn't in the app"
    fi
done < <(find "$APP/Contents" -type f)
request='{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"check","version":"1"}}}'
for arch in arm64 x86_64; do
    if ! arch -$arch /usr/bin/true 2>/dev/null; then echo "This Mac can't run $arch, so that half wasn't tried."; continue; fi
    [ "$(QT_QPA_PLATFORM=offscreen arch -$arch "$APP/Contents/MacOS/Gantlett" --version)" = "Gantlett $VERSION" ] \
        || die "on $arch it doesn't say it's Gantlett $VERSION"
    answer=$(echo "$request" | arch -$arch "$APP/Contents/MacOS/gantlett-mcp")
    [[ $answer == *'"serverInfo"'* ]] || die "the MCP server doesn't answer on $arch"
    echo "Runs on $arch."
done

if [ ${#notary[@]} -gt 0 ]; then
    say "Notarising the app"
    ditto -c -k --keepParent "$APP" "$WORK/app.zip"
    notarise "$WORK/app.zip"
    xcrun stapler staple "$APP"
fi

say "Making the disk image"
OUT=$WORK/Gantlett-$VERSION-mac-older.dmg
NEEDS="This copy is for macOS 13 to 26, on Intel or Apple silicon. On macOS 27 with Apple silicon, get the other Mac download, which does more." \
ASSISTANT="Anthropic’s Claude answers it, with your own key or account, and nothing goes to Anthropic until you allow it." \
OTHERS="This copy also carries Qt, under the GNU Lesser General Public License, version 3. Its license, and how to use your own build of it, are inside the app, in Contents/Resources." \
    "$PORT/../packaging/disk-image.sh" "$APP" "$VERSION" HFS+ UDZO "$OUT"
if [ "$IDENTITY" != - ]; then codesign --force --sign "$IDENTITY" --timestamp "$OUT"; fi
if [ ${#notary[@]} -gt 0 ]; then
    notarise "$OUT"
    xcrun stapler staple "$OUT"
    spctl --assess --type open --context context:primary-signature "$OUT" || die "macOS wouldn't open it"
fi
echo "$OUT"
(cd "$WORK" && shasum -a 256 "$(basename "$OUT")" | tee "$(basename "$OUT").sha256")
if [ ${#notary[@]} -eq 0 ]; then echo "Not notarised, so it's for trying out, not for giving out."; fi
