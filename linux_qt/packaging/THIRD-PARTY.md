What's in the AppImage besides Gantlett
==========================
Gantlett is licensed under the Apache License 2.0 (`LICENSE` and `NOTICE`). The AppImage also carries these libraries, as separate files that it links to dynamically:

- **Qt**, used under the GNU Lesser General Public License, version 3 (`LGPL-3` and `GPL-3`, beside this file). It's the Qt Company's own build, unmodified. Its source is at https://download.qt.io/official_releases/qt/, under the version `qt-version` names.
- **QtKeychain**, under the Modified BSD License (`qtkeychain-COPYING`). Its source is at https://github.com/frankosterfeld/qtkeychain.
- **Libraries from Ubuntu**, each under its own licence, in `libraries/`. Their source is at https://packages.ubuntu.com.

To use your own build of any of them, unpack the AppImage with `--appimage-extract`, replace the file in `squashfs-root/usr/lib`, and run `squashfs-root/AppRun`.
