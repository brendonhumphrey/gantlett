What's in the Mac app besides Gantlett
==========================
Gantlett is licensed under the Apache License 2.0 (`LICENSE` and `NOTICE`, in the folder above). This app, the one for older Macs, also carries:

- **Qt**, used under the GNU Lesser General Public License, version 3 (`LGPL-3.txt` and `GPL-3.txt`, beside this file). It's the Qt Company's own build, unmodified, as separate frameworks and plugins that the app links to dynamically. Its source is at https://download.qt.io/official_releases/qt/, under the version `qt-version` names.

To use your own build of Qt, replace its frameworks in `Contents/Frameworks` and its plugins in `Contents/PlugIns`. macOS then needs the app signed again, which `codesign --force --deep --sign - Gantlett.app` does for your own Mac.
