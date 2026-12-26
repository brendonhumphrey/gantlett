#!/bin/bash
# Builds Gantlett's Mac download: a disk image holding the app, with its MCP server inside.
#
#   packaging/build-mac.sh                       signed for this Mac only, to try it out
#   SIGN_IDENTITY="Developer ID Application" packaging/build-mac.sh      signed to give out
#
# One to give out is notarised by Apple too, when it's told how to sign in, by either:
#   NOTARY_PROFILE                               a profile kept by `notarytool store-credentials`
#   NOTARY_KEY, NOTARY_KEY_ID, NOTARY_ISSUER     an App Store Connect API key's file and its IDs
#
# Needs macOS 27 and Xcode 27. Everything lands in .build/mac, since the MCP server's
# build takes anything in a folder that isn't hidden for its own.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
WORK=${GANTLETT_MAC_WORK:-$ROOT/.build/mac}
IDENTITY=${SIGN_IDENTITY:--}

say() { printf '\n== %s\n' "$*"; }
die() { echo "error: $*" >&2; exit 1; }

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
    codesign --force --sign "$IDENTITY" $stamp --options runtime "$@" "$file"
}

sign_keeping() { # a bundle, signed with what the build allowed it, less the debugger's way in
    local allowed=$WORK/entitlements.plist
    codesign -d --entitlements - --xml "$1" 2>/dev/null > "$allowed"
    [ -s "$allowed" ] || die "$(basename "$1") was built with no entitlements"
    # Apple won't notarise anything a debugger can attach to.
    /usr/libexec/PlistBuddy -c 'Delete :com.apple.security.get-task-allow' "$allowed" 2>/dev/null || true
    sign "$1" --entitlements "$allowed"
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
say "Building the app"
# Xcode's automatic scheme measures test coverage, in Release too, which would slow the app and
# leave a file wherever it's run.
xcodebuild build -quiet -project "$ROOT/gantlett.xcodeproj" -scheme gantlett -configuration Release \
    -destination 'generic/platform=macOS' -derivedDataPath "$WORK/derived" ARCHS=arm64 \
    CODE_SIGN_STYLE=Manual CODE_SIGN_IDENTITY=- DEVELOPMENT_TEAM= \
    ENABLE_CODE_COVERAGE=NO CLANG_COVERAGE_MAPPING=NO

say "Building its MCP server"
swift build --package-path "$ROOT" --scratch-path "$WORK/swift" -c release --product gantlett-mcp

say "Assembling and signing"
rm -rf "$WORK/image"
mkdir -p "$WORK/image"
APP=$WORK/image/Gantlett.app
built=$(find "$WORK/derived/Build/Products/Release" -maxdepth 1 -iname 'gantlett.app')
[ -d "$built" ] || die "the build made no app"
ditto "$built" "$APP"
mkdir -p "$APP/Contents/Helpers"
cp "$WORK/swift/release/gantlett-mcp" "$APP/Contents/Helpers/"
cp "$ROOT/LICENSE" "$ROOT/NOTICE" "$APP/Contents/Resources/"
# From the inside out, since each signature covers what's within it.
sign "$APP/Contents/Helpers/gantlett-mcp"
for inner in "$APP"/Contents/PlugIns/*.appex; do sign_keeping "$inner"; done
[ ! -d "$APP/Contents/Frameworks" ] || die "the app has frameworks now, which this doesn't sign yet"
sign_keeping "$APP"

say "Checking the app"
VERSION=$(plutil -extract CFBundleShortVersionString raw "$APP/Contents/Info.plist")
codesign --verify --deep --strict "$APP"
allows() { codesign -d --entitlements - --xml "$1" 2>/dev/null | grep -q "$2"; }
for part in "$APP" "$APP"/Contents/PlugIns/*.appex "$APP/Contents/Helpers/gantlett-mcp"; do
    ! allows "$part" get-task-allow || die "$(basename "$part") is built for debugging"
done
for part in "$APP"/Contents/PlugIns/*.appex; do
    # Finder only loads a preview that's sandboxed.
    allows "$part" com.apple.security.app-sandbox || die "$(basename "$part") isn't sandboxed"
done
for binary in "$APP"/Contents/MacOS/* "$APP"/Contents/PlugIns/*.appex/Contents/MacOS/*; do
    [ "$(otool -l "$binary" | grep -c __llvm_prf)" = 0 ] || die "$(basename "$binary") measures test coverage"
done
answer=$(echo '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"check","version":"1"}}}' \
    | "$APP/Contents/Helpers/gantlett-mcp")
[[ $answer == *'"serverInfo"'* ]] || die "the MCP server doesn't answer"

if [ ${#notary[@]} -gt 0 ]; then
    say "Notarising the app"
    ditto -c -k --keepParent "$APP" "$WORK/app.zip"
    notarise "$WORK/app.zip"
    xcrun stapler staple "$APP"
fi

say "Making the disk image"
OUT=$WORK/Gantlett-$VERSION-mac.dmg
NEEDS="It needs macOS 27 or later, on Apple silicon." \
ASSISTANT="You choose whether Apple Intelligence or Anthropic’s Claude answers, and nothing goes to Anthropic until you allow it." \
OTHERS="" \
    "$ROOT/packaging/disk-image.sh" "$APP" "$VERSION" APFS ULFO "$OUT"
if [ "$IDENTITY" != - ]; then codesign --force --sign "$IDENTITY" --timestamp "$OUT"; fi
if [ ${#notary[@]} -gt 0 ]; then
    notarise "$OUT"
    xcrun stapler staple "$OUT"
    spctl --assess --type open --context context:primary-signature "$OUT" || die "macOS wouldn't open it"
fi
echo "$OUT"
(cd "$WORK" && shasum -a 256 "$(basename "$OUT")" | tee "$(basename "$OUT").sha256")
if [ ${#notary[@]} -eq 0 ]; then echo "Not notarised, so it's for trying out, not for giving out."; fi
