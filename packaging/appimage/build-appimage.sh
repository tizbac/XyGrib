#!/usr/bin/env bash
#-----------------------------------------------------------------------------
# Build a XyGrib AppImage from a configured and built tree.
#
# Usage:   build-appimage.sh <build-dir> <output-dir>
#
# The build dir must be configured with -DGNU_PACKAGE=ON so that
# `cmake --install` lays out usr/bin/XyGrib plus
# usr/share/openGribs/XyGrib/data inside the AppDir - XyGrib finds its data
# relative to the executable, which is exactly that layout.
#
# Needs `linuxdeploy` and `linuxdeploy-plugin-qt` on PATH (both ship as
# AppImages; set APPIMAGE_EXTRACT_AND_RUN=1 on machines without FUSE).
#-----------------------------------------------------------------------------
set -euo pipefail

BUILD=${1:?usage: build-appimage.sh <build-dir> <output-dir>}
OUT=${2:?}
# Resolve to absolute paths before anything else: we `cd` into $OUT below,
# and linuxdeploy must be handed the same AppDir path we created (a relative
# --appdir would silently resolve to $OUT/$OUT/AppDir after the cd).
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
BUILD="$(cd "$BUILD" && pwd)"
APPDIR="$OUT/AppDir"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"

command -v linuxdeploy >/dev/null || { echo "error: linuxdeploy not on PATH" >&2; exit 1; }
command -v linuxdeploy-plugin-qt >/dev/null || { echo "error: linuxdeploy-plugin-qt not on PATH" >&2; exit 1; }

# Multi-Qt hosts: linuxdeploy-plugin-qt picks the first qmake it finds,
# which may be a Qt5 one. Point it at qmake6 unless the default qmake is
# already Qt6. (Guarded for `set -euo pipefail`: bare qmake may not
# exist at all, e.g. on Ubuntu where only qmake6 ships.)
if [ -z "${QMAKE:-}" ] && command -v qmake6 >/dev/null; then
    qmajor=""
    if command -v qmake >/dev/null 2>&1; then
        qmajor=$(qmake -query QT_VERSION 2>/dev/null | cut -d. -f1 || true)
    fi
    if [ "$qmajor" != "6" ]; then
        export QMAKE="$(command -v qmake6)"
    fi
fi

rm -rf "$APPDIR"
mkdir -p "$APPDIR"
# Install into the AppDir under /usr so the layout matches a system
# install: usr/bin/XyGrib + usr/share/openGribs/XyGrib/data.
DESTDIR="$APPDIR" cmake --install "$BUILD" --prefix /usr

DESKTOP="$APPDIR/usr/share/applications/xygrib.desktop"
if [ ! -f "$DESKTOP" ]; then
    echo "error: $DESKTOP missing - configure the build with -DGNU_PACKAGE=ON" >&2
    exit 1
fi

# Qt's OpenSSL TLS backend dlopen()s libssl/libcrypto at runtime and
# requires them as a matched pair, so ldd-based deployment never sees the
# dependency: only the libcrypto dragged in by krb5/gssapi ends up bundled.
# The plugin then falls back to a *system* libssl of a different OpenSSL
# version, the pair mismatches and every HTTPS request dies with "TLS
# initialization failed" (observed on Debian 13 / OpenSSL 3.5 against a
# 3.0.13-bundled libcrypto). Bundle both explicitly so they always match -
# the plugins' $ORIGIN RUNPATH makes the bundled copies win over system
# ones.
mkdir -p "$APPDIR/usr/lib"
for lib in libssl.so.3 libcrypto.so.3; do
    src=$(ldconfig -p | awk -v l="$lib" '$1 == l {print $NF; exit}')
    if [ -z "$src" ]; then
        echo "error: $lib not found on the build system" >&2
        exit 1
    fi
    cp -a "$src" "$APPDIR/usr/lib/"
    echo "bundled $lib from $src"
done

cd "$OUT"
linuxdeploy --appdir "$APPDIR" \
            --desktop-file "$DESKTOP" \
            --icon-file "$REPO/debian/xygrib.png" \
            --plugin qt \
            --output appimage

APPIMAGE=$(ls -t "$OUT"/*.AppImage 2>/dev/null | head -1 || true)
if [ -z "$APPIMAGE" ]; then
    echo "error: linuxdeploy produced no AppImage" >&2
    exit 1
fi
echo "AppImage: $APPIMAGE"