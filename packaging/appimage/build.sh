#!/usr/bin/env bash
# Builds Housewerk as an AppImage (the window, with `housewerk` inside for "Run as administrator" and CLI use).
#
#   packaging/appimage/build.sh --build [output-dir]    # default output-dir: build/appimage
#   packaging/appimage/build.sh --download-tools ...    # also download linuxdeploy if it is not installed
#
# Without a flag the script prints this help and does nothing: it never downloads anything on its own.
# It uses `linuxdeploy` (and its `appimage` plugin) from PATH, or from $LINUXDEPLOY. With --download-tools it fetches
# linuxdeploy from its GitHub release into the output directory when none is found; the download is not verified
# beyond HTTPS, so review it or install linuxdeploy yourself for reproducible builds.
#
# Build the AppImage on the oldest system you want it to run on (Ubuntu 20.04): it bundles the libraries linuxdeploy
# finds (GLFW) but relies on the host's glibc and OpenGL driver. Needs a configured GUI build tree (GLFW, OpenGL).
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
mode=""
download=0
out=""
for arg in "$@"; do
    case "$arg" in
        --build) mode=build ;;
        --download-tools) download=1; mode=build ;;
        -h|--help) mode="" ;;
        *) out="$arg" ;;
    esac
done
if [ -z "$mode" ]; then
    sed -n '2,15p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
    exit 0
fi

out="${out:-$root/build/appimage}"
mkdir -p "$out"
out="$(cd "$out" && pwd)"

tool="${LINUXDEPLOY:-$(command -v linuxdeploy || true)}"
if [ -z "$tool" ] && [ -x "$out/linuxdeploy-$(uname -m).AppImage" ]; then
    tool="$out/linuxdeploy-$(uname -m).AppImage"
fi
if [ -z "$tool" ]; then
    if [ "$download" -ne 1 ]; then
        echo "build.sh: linuxdeploy not found; install it, set LINUXDEPLOY, or pass --download-tools" >&2
        exit 1
    fi
    tool="$out/linuxdeploy-$(uname -m).AppImage"
    curl -fL --proto '=https' -o "$tool" \
        "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$(uname -m).AppImage"
    chmod +x "$tool"
fi

build="$out/build"
appdir="$out/AppDir"
rm -rf "$appdir"
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DHOUSE_BUILD_GUI=ON \
      -DHOUSE_BUILD_LIGHT=OFF -DHOUSE_BUILD_TESTS=OFF -DHOUSE_UPDATE_CHECK=OFF
cmake --build "$build" -j4
DESTDIR="$appdir" cmake --install "$build" --component cli
DESTDIR="$appdir" cmake --install "$build" --component gui

version="$(head -n 1 "$root/VERSION")"
cd "$out"
VERSION="$version" "$tool" --appdir "$appdir" \
    --desktop-file "$appdir/usr/share/applications/housewerk.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/scalable/apps/housewerk.svg" \
    --executable "$appdir/usr/bin/housewerk-gui" \
    --output appimage
ls -l "$out"/*.AppImage
