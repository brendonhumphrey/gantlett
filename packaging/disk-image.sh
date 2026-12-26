#!/bin/bash
# Makes a Mac download's disk image: the app, Applications to drag it to, and a Read Me, laid out
# over a picture. Both build-mac.sh scripts call it:
#
#   NEEDS=… ASSISTANT=… OTHERS=… disk-image.sh <app> <version> <file system> <format> <out.dmg>
#
# NEEDS, ASSISTANT, and OTHERS are the Read Me's sentences that differ between the two apps: what
# it runs on, who answers the assistant, and anyone else's software in it.
#
# Finder does the laying out, so the first time macOS may ask to let the terminal control it. The
# window opens for a moment. PLAIN_IMAGE=1 leaves the layout out, for a Mac with nobody signed in.
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
APP=$1 VERSION=$2 FS=$3 FORMAT=$4 OUT=$5
NAME="Gantlett $VERSION"
TEMP=$(mktemp -d)
MOUNT=
finish() {
    [ -z "$MOUNT" ] || hdiutil detach -quiet -force "$MOUNT" || true
    rm -rf "$TEMP"
}
trap finish EXIT
die() { echo "error: $*" >&2; exit 1; }

files=$TEMP/files
mkdir -p "$files/.background"
ditto "$APP" "$files/Gantlett.app"
ln -s /Applications "$files/Applications"
swift "$HERE/disk-image-art.swift" "$files/.background/background.tiff"

VERSION=$VERSION python3 - "$HERE/read-me.html" "$TEMP/read-me.html" <<'PY'
import html, os, sys
text = open(sys.argv[1], encoding="utf-8").read()
for name in ("version", "needs", "assistant", "others"):
    text = text.replace("{{%s}}" % name, html.escape(os.environ.get(name.upper(), ""), quote=False))
assert "{{" not in text.split("-->", 1)[1]
open(sys.argv[2], "w", encoding="utf-8").write(text)
PY
textutil -convert rtf -output "$files/Read Me.rtf" "$TEMP/read-me.html"

hdiutil create -quiet -volname "$NAME" -srcfolder "$files" -fs "$FS" -format UDRW "$TEMP/work.dmg"
MOUNT=$(hdiutil attach -readwrite -noverify -noautoopen "$TEMP/work.dmg" | sed -n 's|.*\(/Volumes/.*\)|\1|p' | tail -1)
[ -d "$MOUNT" ] || die "the disk image didn't open"
xcrun SetFile -a E "$MOUNT/Read Me.rtf"         # its name without the ending; on the app this would break its signature

if [ -z "${PLAIN_IMAGE:-}" ]; then
    # The places match disk-image-art.swift.
    osascript - "$MOUNT" <<'SCRIPT' || die "Finder couldn't lay the disk image out (PLAIN_IMAGE=1 does without)"
on run argv
    with timeout of 60 seconds
        tell application "Finder"
            set theDisk to (POSIX file (item 1 of argv)) as alias
            open theDisk
            delay 1
            set theWindow to container window of theDisk
            set current view of theWindow to icon view
            set toolbar visible of theWindow to false
            set statusbar visible of theWindow to false
            set bounds of theWindow to {200, 160, 860, 628}
            set theOptions to icon view options of theWindow
            set arrangement of theOptions to not arranged
            set icon size of theOptions to 112
            set text size of theOptions to 13
            set background picture of theOptions to (POSIX file ((item 1 of argv) & "/.background/background.tiff")) as alias
            set position of item "Gantlett.app" of theDisk to {180, 190}
            set position of item "Applications" of theDisk to {480, 190}
            set position of item "Read Me.rtf" of theDisk to {330, 340}
            update theDisk without registering applications
            delay 2
            close theWindow
        end tell
    end timeout
end run
SCRIPT
    for _ in 1 2 3 4 5 6 7 8 9 10; do [ ! -s "$MOUNT/.DS_Store" ] || break; sleep 1; done
    [ -s "$MOUNT/.DS_Store" ] || die "Finder didn't keep the layout"
fi
# The disk's own icon. This comes last because Finder throws it away while it lays things out.
icon=$(plutil -extract CFBundleIconFile raw "$APP/Contents/Info.plist")
cp "$APP/Contents/Resources/${icon%.icns}.icns" "$MOUNT/.VolumeIcon.icns"
xcrun SetFile -a C "$MOUNT"
rm -rf "$MOUNT/.fseventsd" "$MOUNT/.Trashes"
codesign --verify --deep --strict "$MOUNT/Gantlett.app"
[ -s "$MOUNT/.VolumeIcon.icns" ] || die "the disk image lost its icon"
sync
for try in 1 2 3 4 5; do   # Finder can hold on to it for a moment
    if hdiutil detach -quiet "$MOUNT"; then MOUNT=; break; fi
    sleep 2
done
[ -z "$MOUNT" ] || die "the disk image is still in use"
rm -f "$OUT"
hdiutil convert -quiet "$TEMP/work.dmg" -format "$FORMAT" -o "$OUT"
