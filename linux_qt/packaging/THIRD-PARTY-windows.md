What's installed besides Gantlett
==========================
Gantlett is licensed under the Apache License 2.0 (`LICENSE` and `NOTICE`). The Windows version also installs these libraries, as separate files that it links to dynamically:

- **Qt**, used under the GNU Lesser General Public License, version 3 (`LGPL-3.txt` and `GPL-3.txt`, beside this file). It's the Qt Company's own build, unmodified. Its source is at https://download.qt.io/official_releases/qt/, under the version `qt-version.txt` names.
- **QtKeychain**, under the Modified BSD License (`qtkeychain-COPYING.txt`). Its source is at https://github.com/frankosterfeld/qtkeychain.
- **The MinGW-w64 runtime**, which came with Qt: `libgcc` and `libstdc++`, under the GNU General Public License, version 3, with the GCC Runtime Library Exception, and `winpthread`, under the MIT and BSD licenses. Their source is at https://gcc.gnu.org and https://www.mingw-w64.org.

To use your own build of any of them, replace its file in the `bin` or `plugins` folder.
