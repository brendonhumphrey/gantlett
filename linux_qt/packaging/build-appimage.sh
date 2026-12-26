#!/bin/bash
# Builds Gantlett's AppImage: the app, its MCP server, and the Qt they need, in one file.
#
#   packaging/build-appimage.sh                  in an Ubuntu container (podman or docker)
#   packaging/build-appimage.sh --here           on this machine, which has the packages
#   packaging/build-appimage.sh --here --install-packages    ...or installs them first
#
# An AppImage runs on systems as new as the one it was built on, or newer, so a release is
# built on Ubuntu 24.04 whatever the machine: in the container, or on a 24.04 CI runner.
# Everything lands in linux_qt/build-appimage, and what's downloaded is kept for next time.
set -euo pipefail
export LANG=C.UTF-8

BASE_IMAGE=docker.io/library/ubuntu:24.04
QT_VERSION=6.11.1
AQT_VERSION=3.3.0
QTKEYCHAIN_COMMIT=e63da2868465db18eb35a312b2635c26fdc46923   # v0.14.0
LINUXDEPLOY=1-alpha-20251107-1
APPIMAGETOOL=1.9.1
RUNTIME=20251108

PORT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
WORK=${GANTLETT_APPIMAGE_WORK:-$PORT/build-appimage}
VERSION=$(sed -nE 's/^project\(Gantlett VERSION ([0-9.]+).*/\1/p' "$PORT/CMakeLists.txt")
ARCH=$(uname -m); ARCH=${ARCH/arm64/aarch64}   # as a Mac calls it

case "$ARCH" in
    x86_64)
        AQT_HOST=linux AQT_ARCH=linux_gcc_64 QT_DIR=gcc_64
        LINUXDEPLOY_SHA=c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
        APPIMAGETOOL_SHA=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
        RUNTIME_SHA=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d ;;
    aarch64)
        AQT_HOST=linux_arm64 AQT_ARCH=linux_gcc_arm64 QT_DIR=gcc_arm64
        LINUXDEPLOY_SHA=620095110d693282b8ebeb244a95b5e911cf8f65f76c88b4b47d16ae6346fcff
        APPIMAGETOOL_SHA=f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158
        RUNTIME_SHA=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444 ;;
    *) echo "No AppImage tools for $ARCH." >&2; exit 1 ;;
esac

say() { printf '\n== %s\n' "$*"; }
die() { echo "error: $*" >&2; exit 1; }

in_container() {
    local engine
    engine=$(command -v podman || command -v docker) || die "needs podman or docker, or --here on Ubuntu 24.04"
    mkdir -p "$WORK"
    say "Building in $BASE_IMAGE with $(basename "$engine")"
    # The source is read-only in there; only the work folder is written.
    "$engine" run --rm --security-opt label=disable \
        -v "$(dirname "$PORT")":/src:ro -v "$WORK":/work \
        -e GANTLETT_APPIMAGE_WORK=/work -e OWNER="$(id -u):$(id -g)" -e DOCKER="$([[ $engine == *docker ]] && echo 1 || true)" \
        "$BASE_IMAGE" bash -c '
            /src/linux_qt/packaging/build-appimage.sh --here --install-packages; status=$?
            # Docker leaves root owning what it wrote. Rootless podman maps it back itself.
            [ -z "$DOCKER" ] || chown -R "$OWNER" /work
            exit $status'
    say "Built"
    ls -lh "$WORK/Gantlett-$VERSION-$ARCH.AppImage"
}

install_packages() {
    local sudo=; [ "$(id -u)" = 0 ] || sudo=sudo
    say "Installing packages"
    $sudo env DEBIAN_FRONTEND=noninteractive apt-get update -qq
    # The toolchain; what Qt and its plugins link to; and what the checks run on.
    $sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
        build-essential cmake ninja-build git curl ca-certificates file python3-venv pkg-config \
        desktop-file-utils shared-mime-info tzdata unzip \
        libgl-dev libegl-dev libopengl-dev libvulkan-dev libxkbcommon-dev libxkbcommon-x11-0 \
        libfontconfig1 libfreetype6 libglib2.0-0t64 libdbus-1-3 libssl3t64 libcups2t64 libsecret-1-dev \
        libx11-xcb1 libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
        libxcb-render-util0 libxcb-shape0 libxcb-shm0 libxcb-sync1 libxcb-xfixes0 libxcb-xinerama0 \
        libxcb-xkb1 libxcb-glx0 libwayland-client0 libwayland-cursor0 libwayland-egl1 \
        xvfb xauth fonts-dejavu-core fonts-liberation > /dev/null
}

fetch() { # url sha256 file
    if ! echo "$2  $3" | sha256sum --check --status 2>/dev/null; then
        curl -fsSL --retry 3 -o "$3" "$1"
        echo "$2  $3" | sha256sum --check --quiet || die "$1 isn't the file expected"
    fi
    chmod +x "$3"
}

get_tools() {
    say "Getting Qt $QT_VERSION and the AppImage tools"
    local tools=$WORK/tools gh=https://github.com
    mkdir -p "$tools"
    fetch $gh/linuxdeploy/linuxdeploy/releases/download/$LINUXDEPLOY/linuxdeploy-$ARCH.AppImage $LINUXDEPLOY_SHA "$tools/linuxdeploy"
    fetch $gh/AppImage/appimagetool/releases/download/$APPIMAGETOOL/appimagetool-$ARCH.AppImage $APPIMAGETOOL_SHA "$tools/appimagetool"
    fetch $gh/AppImage/type2-runtime/releases/download/$RUNTIME/runtime-$ARCH $RUNTIME_SHA "$tools/runtime"

    QT=$WORK/qt/$QT_VERSION/$QT_DIR
    if [ ! -e "$WORK/qt/$QT_VERSION.done" ]; then
        python3 -m venv "$WORK/aqt"
        "$WORK/aqt/bin/pip" install -q "aqtinstall==$AQT_VERSION"
        (cd "$WORK" && "$WORK/aqt/bin/aqt" install-qt "$AQT_HOST" desktop "$QT_VERSION" "$AQT_ARCH" \
            -O "$WORK/qt" --archives qtbase qtsvg icu)
        touch "$WORK/qt/$QT_VERSION.done"
    fi

    KEYCHAIN=$WORK/qtkeychain
    if [ ! -e "$KEYCHAIN/$QTKEYCHAIN_COMMIT.done" ]; then
        # By commit, which is its own checksum.
        [ -d "$KEYCHAIN/src" ] || git clone -q $gh/frankosterfeld/qtkeychain.git "$KEYCHAIN/src"
        git -c safe.directory='*' -C "$KEYCHAIN/src" checkout -q $QTKEYCHAIN_COMMIT
        cmake -S "$KEYCHAIN/src" -B "$KEYCHAIN/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_WITH_QT6=ON \
            -DBUILD_TRANSLATIONS=OFF -DBUILD_TEST_APPLICATION=OFF -DCMAKE_PREFIX_PATH="$QT" \
            -DCMAKE_INSTALL_PREFIX="$KEYCHAIN/installed" -DCMAKE_INSTALL_LIBDIR=lib > /dev/null
        cmake --build "$KEYCHAIN/build" > /dev/null
        cmake --install "$KEYCHAIN/build" > /dev/null
        touch "$KEYCHAIN/$QTKEYCHAIN_COMMIT.done"
    fi
}

build_and_test() {
    say "Building Gantlett $VERSION"
    cmake -S "$PORT" -B "$WORK/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_PREFIX_PATH="$QT;$KEYCHAIN/installed"
    cmake --build "$WORK/build"
    grep -q 'Qt6Keychain_DIR:PATH=/' "$WORK/build/CMakeCache.txt" || die "built without QtKeychain"

    say "Testing"
    QT_QPA_PLATFORM=offscreen LD_LIBRARY_PATH="$KEYCHAIN/installed/lib" \
        ctest --test-dir "$WORK/build" --output-on-failure -j "$(nproc)"
}

assemble() {
    say "Assembling"
    local app=$WORK/AppDir plugin args=() docs=$WORK/AppDir/usr/share/doc/gantlett
    rm -rf "$app"
    DESTDIR=$app cmake --install "$WORK/build" > /dev/null
    desktop-file-validate "$app/usr/share/applications/gantlett.desktop"

    # Qt's plugins, chosen here rather than guessed: X11, Wayland, and offscreen (which the
    # MCP server runs on), the portal for the desktop's file dialogs and dark mode, printing,
    # pictures, input methods, and TLS. Not the GTK theme, which would bring GTK with it.
    ls "$QT"/plugins/platforms/libqwayland*.so > /dev/null || die "this Qt has no Wayland plugin"
    mkdir -p "$app/usr/plugins"
    for plugin in platforms/libqxcb.so 'platforms/libqwayland*.so' platforms/libqoffscreen.so \
            platformthemes/libqxdgdesktopportal.so 'xcbglintegrations/*.so' 'wayland-*/*.so' \
            'platforminputcontexts/*.so' 'imageformats/*.so' 'iconengines/*.so' \
            printsupport/libcupsprintersupport.so tls/libqopensslbackend.so tls/libqcertonlybackend.so; do
        # shellcheck disable=SC2086  # the patterns are meant to expand
        (cd "$QT/plugins" && cp --parents $plugin "$app/usr/plugins/") || die "this Qt has no $plugin"
    done
    while IFS= read -r plugin; do args+=(--deploy-deps-only "$plugin"); done < <(find "$app/usr/plugins" -name '*.so')
    # Qt opens OpenSSL by name when it's first needed, so nothing links to it.
    for plugin in libssl.so.3 libcrypto.so.3; do
        args+=(--library "$(ldconfig -p | awk -v name=$plugin '$1 == name { print $NF; exit }')")
    done
    printf '[Paths]\nPrefix = ..\nPlugins = plugins\n' > "$app/usr/bin/qt.conf"

    # Containers have no FUSE, so the tools unpack themselves to run. The libraries come
    # stripped, and linuxdeploy's own strip is older than what built them.
    export APPIMAGE_EXTRACT_AND_RUN=1
    NO_STRIP=1 LD_LIBRARY_PATH="$QT/lib:$KEYCHAIN/installed/lib" "$WORK/tools/linuxdeploy" --appdir "$app" \
        --executable "$app/usr/bin/gantlett" --executable "$app/usr/bin/gantlett-mcp" \
        --desktop-file "$app/usr/share/applications/gantlett.desktop" \
        --icon-file "$app/usr/share/icons/hicolor/scalable/apps/gantlett.svg" \
        --custom-apprun "$PORT/packaging/AppRun" "${args[@]}" > "$WORK/linuxdeploy.log" 2>&1 \
        || { tail -40 "$WORK/linuxdeploy.log"; die "linuxdeploy failed"; }
    chmod +x "$app/AppRun"

    # What everything in it asks us to pass on.
    cp "$PORT/packaging/THIRD-PARTY.md" /usr/share/common-licenses/{LGPL-3,GPL-3} "$docs/"
    cp "$KEYCHAIN/src/COPYING" "$docs/qtkeychain-COPYING"
    echo "$QT_VERSION" > "$docs/qt-version"
    mkdir -p "$docs/libraries"
    local lib path package
    for lib in "$app"/usr/lib/*.so*; do
        path=$(ldconfig -p | awk -v name="$(basename "$lib")" '$1 == name { print $NF; exit }')
        [ -n "$path" ] || continue
        package=$(dpkg -S "*/$(basename "$(readlink -f "$path")")" 2>/dev/null | head -1 | cut -d: -f1) || true
        [ -n "$package" ] || die "don't know whose $lib is, so can't include its licence"
        cp -L "/usr/share/doc/$package/copyright" "$docs/libraries/$package.txt"
    done
}

pack_and_check() {
    say "Packing"
    local out=$WORK/Gantlett-$VERSION-$ARCH.AppImage answer newest
    ARCH=$ARCH "$WORK/tools/appimagetool" --no-appstream --runtime-file "$WORK/tools/runtime" "$WORK/AppDir" "$out" \
        > "$WORK/appimagetool.log" 2>&1 || { tail -20 "$WORK/appimagetool.log"; die "appimagetool failed"; }

    say "Checking the AppImage"
    # What linuxdeploy leaves out, since every desktop has its own (OpenGL, X11, fonts).
    echo "Left to the desktop: $(find "$WORK/AppDir/usr" -type f \( -name '*.so*' -o -path '*/bin/gantlett*' \) -exec ldd {} + 2>/dev/null \
        | awk -v app="$WORK/AppDir" '$2 == "=>" && $3 ~ /^\// && index($3, app) != 1 { print $1 }' | sort -u | tr '\n' ' ')"
    # Every library is either in it or one linuxdeploy leaves to the desktop, and there's none
    # it can't find.
    if find "$WORK/AppDir/usr" -type f \( -name '*.so*' -o -path '*/bin/gantlett*' \) -exec ldd {} + 2>/dev/null | grep 'not found'; then
        die "libraries are missing"
    fi
    [ "$(QT_QPA_PLATFORM=offscreen "$out" --version)" = "Gantlett $VERSION" ] || die "it doesn't say it's Gantlett $VERSION"
    answer=$(echo '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"check","version":"1"}}}' | "$out" --mcp)
    [[ $answer == *'"serverInfo"'* ]] || die "the MCP server doesn't answer"
    # On X11 it opens a chart and stays up until it's stopped (124 is timeout's own).
    local status=0
    timeout 10 xvfb-run -a env QT_QPA_PLATFORM=xcb "$out" "$PORT/../samples/Autonomous Vehicle Retrofit.gantt" || status=$?
    [ $status = 124 ] || die "it doesn't stay open on X11 (it ended with $status)"

    newest=$(find "$WORK/AppDir/usr" -type f \( -name '*.so*' -o -path '*/bin/gantlett*' \) -exec objdump -T {} + 2>/dev/null \
        | grep -oE 'GLIBC_[0-9]+\.[0-9]+' | sort -uV | tail -1)
    echo "Runs on systems with ${newest/_/ } or newer."
    (cd "$WORK" && sha256sum "$(basename "$out")" | tee "$(basename "$out").sha256")
}

here= packages=
for option in "$@"; do
    case "$option" in
        --here) here=1 ;;
        --install-packages) packages=1 ;;
        *) sed -n '2,/^set /p' "${BASH_SOURCE[0]}" | sed '$d; s/^# \{0,1\}//'; exit 2 ;;
    esac
done
[ -n "$VERSION" ] || die "CMakeLists.txt doesn't say which version this is"
if [ -z "$here" ]; then in_container; exit; fi
mkdir -p "$WORK"
[ -z "$packages" ] || install_packages
get_tools
build_and_test
assemble
pack_and_check
