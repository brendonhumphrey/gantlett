# The LibreOffice side of paste_test.sh, over UNO. "open DIR" opens an empty Impress
# presentation; "report DIR" lists the shapes on its first slide, names the pictures embedded,
# and saves the slide there as pasted.odp and pasted.png.
import os, sys, time, uno, zipfile
from com.sun.star.beans import PropertyValue
def prop(n, v):
    p = PropertyValue(); p.Name = n; p.Value = v; return p
local = uno.getComponentContext()
resolver = local.ServiceManager.createInstanceWithContext("com.sun.star.bridge.UnoUrlResolver", local)
for _ in range(60):
    try:
        ctx = resolver.resolve("uno:socket,host=localhost,port=%s;urp;StarOffice.ComponentContext" % os.environ.get("PORT", "2002")); break
    except Exception: time.sleep(1)
desktop = ctx.ServiceManager.createInstanceWithContext("com.sun.star.frame.Desktop", ctx)
if sys.argv[1] == "open":
    desktop.loadComponentFromURL("private:factory/simpress", "_blank", 0, ())
    print("opened"); sys.exit(0)
doc = desktop.getCurrentComponent()
page = doc.getDrawPages().getByIndex(0)
print("shapes:", page.getCount())
for i in range(page.getCount()):
    s = page.getByIndex(i); z = s.getSize()
    print("  ", s.getShapeType(), "%.1f x %.1f cm" % (z.Width / 1000, z.Height / 1000))
out = sys.argv[2]
doc.storeToURL("file://" + out + "/pasted.png", (prop("FilterName", "impress_png_Export"),))
doc.storeToURL("file://" + out + "/pasted.odp", ())
doc.close(True)
for name in zipfile.ZipFile(out + "/pasted.odp").namelist():
    if name.startswith("Pictures/"):
        print("   embedded", name.rsplit(".", 1)[-1])
