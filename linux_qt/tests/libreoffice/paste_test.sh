#!/bin/sh
# Pastes a Gantlett chart into LibreOffice Impress the way a person would, and reports what
# landed. Everything runs on a private X server, so nothing appears on the desktop and the
# desktop's clipboard is left alone.
#
#   tests/libreoffice/paste_test.sh [chart.gantt] [vcl-plugin]
#
# Run from linux_qt/ after building. tst_ui's clipboardHold test holds the chart on the
# clipboard (GANTLETT_CLIPBOARD_ONLY, _RAW, and _DUMP there vary what it offers), LibreOffice
# is driven over UNO, and Ctrl+V is a real key press through XTEST, since pasting through UNO
# doesn't read another application's clipboard. It needs Xvfb, LibreOffice with its Python
# bridge (libreoffice-pyuno), and python-xlib, which it installs into a private virtualenv
# the first time. The slide is saved as pasted.odp and pasted.png in $OUT (/tmp/gantlett-paste).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
CHART=${1:-$HERE/../../../samples/Autonomous Vehicle Retrofit.gantt}
PLUGIN=${2:-gtk3}
OUT=${OUT:-/tmp/gantlett-paste}
VENV=${VENV:-/tmp/gantlett-xlib}
DISPLAY_NUMBER=${DISPLAY_NUMBER:-:95}
PORT=${PORT:-2095}

[ -x "$VENV/bin/python" ] || { python3 -m venv "$VENV" && "$VENV/bin/pip" -q install python-xlib; } || exit 1
rm -rf "$OUT" && mkdir -p "$OUT"

Xvfb "$DISPLAY_NUMBER" -screen 0 1600x1000x24 >/dev/null 2>&1 & XVFB=$!
sleep 1
# GTK would otherwise find the desktop's Wayland socket and open there instead.
export DISPLAY=$DISPLAY_NUMBER GDK_BACKEND=x11 QT_QPA_PLATFORM=xcb
unset WAYLAND_DISPLAY

GANTLETT_CLIPBOARD_HOLD=180 GANTLETT_CLIPBOARD_FILE="$CHART" ./build/tst_ui clipboardHold > "$OUT/hold.log" 2>&1 & HOLD=$!
until grep -q holding "$OUT/hold.log" || ! kill -0 $HOLD 2>/dev/null; do sleep 0.5; done
sed -n 's/.*clipboardHold() //p' "$OUT/hold.log"

SAL_USE_VCLPLUGIN=$PLUGIN soffice -env:UserInstallation=file://$OUT/profile --norestore --nologo --nodefault \
    --accept="socket,host=localhost,port=$PORT;urp;" > "$OUT/soffice.log" 2>&1 & OFFICE=$!
PORT=$PORT timeout 90 python3 "$HERE/lo_report.py" open "$OUT"
sleep 4
"$VENV/bin/python" "$HERE/ctrlv.py"
sleep "${WAIT:-10}"
PORT=$PORT timeout 90 python3 "$HERE/lo_report.py" report "$OUT"

kill $HOLD $OFFICE 2>/dev/null
sleep 1
pkill -9 -f "UserInstallation=file://$OUT/profile" 2>/dev/null
kill $XVFB 2>/dev/null
