# The keyboard side of paste_test.sh: focus the LibreOffice Impress window on $DISPLAY and
# press Ctrl+V (or the keys given) through XTEST, as a person would.
import sys, time
from Xlib import X, XK, display
from Xlib.ext import xtest
d = display.Display()
root = d.screen().root

NET_WM_NAME = d.intern_atom("_NET_WM_NAME")
UTF8 = d.intern_atom("UTF8_STRING")

def name_of(w):
    try:
        p = w.get_full_property(NET_WM_NAME, UTF8)
        if p and p.value:
            return p.value.decode() if isinstance(p.value, bytes) else str(p.value)
        return str(w.get_wm_name() or "")
    except Exception:
        return ""

def find(w):
    name = name_of(w)
    if "Impress" in name and w.get_attributes().map_state == X.IsViewable:
        return w
    for c in w.query_tree().children:
        r = find(c)
        if r: return r
    return None

win = None
for _ in range(40):
    win = find(root)
    if win: break
    time.sleep(0.5)
if not win:
    print("no Impress window among:", [name_of(c) for c in root.query_tree().children if name_of(c)]); sys.exit(1)
print("window:", name_of(win))
win.set_input_focus(X.RevertToParent, X.CurrentTime); d.sync(); time.sleep(0.5)
geom = win.get_geometry()
# click in the middle of the slide area, then paste
xtest.fake_input(d, X.MotionNotify, x=geom.x + geom.width // 2, y=geom.y + geom.height // 2); d.sync()
keys = sys.argv[1:] or ["Control_L", "v"]
codes = [d.keysym_to_keycode(XK.string_to_keysym(k)) for k in keys]
for c in codes: xtest.fake_input(d, X.KeyPress, c)
for c in reversed(codes): xtest.fake_input(d, X.KeyRelease, c)
d.sync(); print("sent", "+".join(keys))
