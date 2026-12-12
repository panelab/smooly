#!/bin/bash
# Make smooly.app self-contained and no bigger than it needs to be.
#
#   scripts/mac_bundle.sh build/src/app/smooly.app
#
# macdeployqt copies in the Qt that the binary and the QML imports ask for, plus every
# plugin of the categories it knows. This then drops the plugins smooly never loads and
# every framework nothing in the bundle links to any more, and re-signs (ad-hoc unless
# SMOOLY_CODESIGN_IDENTITY is set). Used by CI and the release, so both ship the same thing.
set -euo pipefail
app="$1"
[ -d "$app/Contents/MacOS" ] || { echo "usage: $0 path/to/smooly.app" >&2; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd)

macdeployqt "$app" -qmldir="$root/src/app/qml"
echo "after macdeployqt: $(du -sm "$app" | cut -f1) MB"

# Plugins: smooly draws SVG icons and nothing else, and has no database or PDF in it.
plug="$app/Contents/PlugIns"
rm -rf "$plug/sqldrivers" "$plug/multimedia" "$plug/position" "$plug/qmltooling" "$plug/generic"
if [ -d "$plug/imageformats" ]; then
    find "$plug/imageformats" -type f ! -name 'libqsvg*' -delete
fi

# QML modules: macdeployqt brings every module the Qt Quick plugins could ever import. smooly
# imports QtQuick, its Layouts, Window, Templates and the Basic controls; the rest goes.
qml="$app/Contents/Resources/qml"
if [ -d "$qml" ]; then
    for m in QtQuick/Controls/Fusion QtQuick/Controls/Imagine QtQuick/Controls/Material \
             QtQuick/Controls/Universal QtQuick/Controls/FluentWinUI3 QtQuick/Controls/macOS \
             QtQuick/Controls/iOS QtQuick/Controls/designer QtQuick/NativeStyle QtQuick/Dialogs \
             QtQuick/Particles QtQuick/Shapes QtQuick/Effects QtQuick/VectorImage \
             QtQuick/LocalStorage QtQuick/tooling QtQuick/Timeline QtQuick/Pdf QtQuick/Scene2D \
             QtQuick/Scene3D QtQuick3D QtQml/XmlListModel QtQml/StateMachine QtTest Qt/labs \
             QtCore QtNetwork QtMultimedia QtWebEngine QtWebView QtPositioning QtLocation; do
        rm -rf "${qml:?}/$m"
    done
    echo "QML modules kept:"; (cd "$qml" && find . -name qmldir | sed 's|/qmldir$||; s|^\./||' | sort | tr '\n' ' '); echo
fi

# Frameworks: keep what something still links to (the app, the plugins and QML modules that
# are left, and the frameworks those need in turn); repeat until nothing more falls away.
fw="$app/Contents/Frameworks"
while :; do
    # One line per link: "<file that links> <what it links to>".
    links=$(find "$app/Contents" -type f \( -name '*.dylib' -o -perm -u+x \) 2>/dev/null |
            while read -r f; do otool -L "$f" 2>/dev/null | awk -v f="$f" 'NR > 1 { print f " " $1 }'; done)
    removed=0
    for d in "$fw"/Qt*.framework; do
        [ -d "$d" ] || continue
        name=$(basename "$d" .framework)
        # Used when a file outside the framework itself links to it.
        used=$(printf '%s\n' "$links" | awk -v own="$d/" -v want="/$name.framework/" \
               'index($2, want) && index($1, own) != 1 { n++ } END { print n + 0 }')
        if [ "$used" = 0 ]; then echo "unused: $name"; rm -rf "$d"; removed=1; fi
    done
    [ "$removed" = 1 ] || break
done

# Headers and static metadata have no use at run time.
find "$fw" -type d \( -name Headers -o -name '*.prl' \) -prune -exec rm -rf {} + 2>/dev/null || true
find "$fw" -type l ! -exec test -e {} \; -delete 2>/dev/null || true          # links left dangling

codesign --force --deep --sign "${SMOOLY_CODESIGN_IDENTITY:--}" "$app"
codesign --verify --deep --strict "$app"

echo "frameworks kept: $(ls "$fw" | sed 's/\.framework$//' | tr '\n' ' ')"
echo "smooly.app: $(du -sm "$app" | cut -f1) MB"
