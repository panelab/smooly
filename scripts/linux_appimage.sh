#!/bin/sh
# linux_appimage.sh APPDIR VERSION: turn an installed AppDir (DESTDIR=APPDIR cmake --install)
# into smooly-VERSION-x86_64.AppImage. The release job runs this; run it locally the same way,
# with qmake of the Qt to bundle on PATH (or in $QMAKE) and linuxdeploy plus
# linuxdeploy-plugin-qt in the current directory or on PATH.
#
# The AppImage runs natively on Wayland and X11. On a Wayland session it must not need
# XWayland: when XWayland's socket is missing, an xcb-only build aborts with "no Qt platform
# plugin could be initialized".
set -eu

appdir=${1:?usage: linux_appimage.sh APPDIR VERSION}
version=${2:?usage: linux_appimage.sh APPDIR VERSION}
here=$(cd "$(dirname "$0")/.." && pwd)

PATH="$PWD:$PATH"
qmake=${QMAKE:-$(command -v qmake6 || command -v qmake)}
plugins=$("$qmake" -query QT_INSTALL_PLUGINS)

# The compositor's client libraries come from the system, never from the bundle: every
# Wayland system has them, and its Mesa needs the same or a newer libwayland-client than
# the one it was built with. A bundled older copy breaks EGL there ("undefined symbol:
# wl_proxy_marshal_flags" and the like).
excludes="--exclude-library=libwayland-client.so* --exclude-library=libwayland-cursor.so*
          --exclude-library=libwayland-egl.so* --exclude-library=libwayland-server.so*"

# 1. The app, Qt, QML and the platform plugins: xcb for X11, wayland-egl and wayland-generic
#    (wl_shm, for when EGL can't start) for Wayland.
export QMAKE="$qmake"
export QML_SOURCES_PATHS="$here/src/app/qml" EXTRA_QT_MODULES=svg
export EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so"
# shellcheck disable=SC2086
linuxdeploy --appdir "$appdir" --plugin qt $excludes
# The qt plugin deploys with its own linuxdeploy run, which doesn't get $excludes.
rm -rf "$appdir"/usr/lib/libwayland-* "$appdir"/usr/share/doc/libwayland-*

# 2. What the Wayland platform plugins load at run time, which linuxdeploy-plugin-qt doesn't
#    deploy: the shell (xdg-shell is the window protocol every compositor speaks), title-bar
#    decorations for compositors that leave them to the client (GNOME), and the EGL glue.
copy() {   # copy DIR FILE...: plugins/DIR/FILE into the AppDir
    d=$1; shift
    mkdir -p "$appdir/usr/plugins/$d"
    for f in "$@"; do cp "$plugins/$d/$f" "$appdir/usr/plugins/$d/"; done
}
copy wayland-shell-integration libxdg-shell.so libwl-shell-plugin.so
copy wayland-decoration-client libbradient.so $(cd "$plugins/wayland-decoration-client" && ls libadwaita.so 2>/dev/null || true)
copy wayland-graphics-integration-client libqt-plugin-wayland-egl.so

# 3. Their dependencies, the RUNPATH that finds usr/lib, and the AppImage itself.
export VERSION="$version"
set --
for f in "$appdir"/usr/plugins/wayland-*/*.so; do set -- "$@" "--deploy-deps-only=$f"; done
# shellcheck disable=SC2086
linuxdeploy --appdir "$appdir" "$@" $excludes --output appimage

want="smooly-$version-x86_64.AppImage"
for f in smooly-*.AppImage; do [ "$f" = "$want" ] || mv "$f" "$want"; done   # linuxdeploy may already use this name

# Refuse an AppImage that would need XWayland, or that carries the compositor's libraries.
for p in platforms/libqxcb.so platforms/libqwayland-egl.so platforms/libqwayland-generic.so \
         wayland-shell-integration/libxdg-shell.so wayland-graphics-integration-client/libqt-plugin-wayland-egl.so; do
    [ -f "$appdir/usr/plugins/$p" ] || { echo "linux_appimage.sh: $p missing from the AppImage" >&2; exit 1; }
done
if ls "$appdir"/usr/lib/libwayland-* >/dev/null 2>&1; then
    echo "linux_appimage.sh: libwayland-* bundled; it must come from the system" >&2; exit 1
fi
echo "$want"
