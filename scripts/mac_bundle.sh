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

# QML plugins: macdeployqt copies every Qt Quick plugin there is into PlugIns/quick (all
# eight control styles, particles, dialogs...) and links each from its module directory in
# Resources/qml. smooly imports QtQuick, its Layouts, Window and Templates, and the Basic
# controls; those and what they import themselves stay, every other module goes.
keep="libqmlplugin libmodelsplugin libworkerscriptplugin libqtquick2plugin libqquicklayoutsplugin
      libquickwindowplugin libqtquicktemplates2plugin libqtquickcontrols2plugin
      libqtquickcontrols2implplugin libqtquickcontrols2basicstyleplugin
      libqtquickcontrols2basicstyleimplplugin"
qml="$app/Contents/Resources/qml"
if [ -d "$plug/quick" ]; then
    for f in "$plug/quick"/*.dylib; do
        case " $(echo $keep) " in *" $(basename "$f" .dylib) "*) ;; *) rm -f "$f";; esac
    done
    # A module whose plugin is gone goes too (its link now points nowhere).
    # Listed first, removed after: deleting directories under a running find makes it fail.
    gone=$(find "$qml" -type l ! -exec test -e {} \; -print 2>/dev/null || true)
    printf '%s\n' "$gone" | while read -r l; do [ -z "$l" ] || rm -rf "$(dirname "$l")"; done
    echo "QML plugins kept: $(ls "$plug/quick" | tr '\n' ' ')"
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
# The designated requirement is what macOS matches the Accessibility permission against.
# With a certificate it names the bundle id and the certificate, the same every release;
# ad-hoc it is a hash of this build only, so updates lose the permission.
req=$(codesign -d -r- "$app" 2>&1 | sed -n 's/^designated => //p')
echo "designated requirement: $req"
if [ -n "${SMOOLY_CODESIGN_IDENTITY:-}" ] && ! printf '%s' "$req" | grep -q 'identifier "com.smooly.app"'; then
    echo "error: signed with $SMOOLY_CODESIGN_IDENTITY but the requirement doesn't name com.smooly.app" >&2
    exit 1
fi

echo "frameworks kept: $(ls "$fw" | sed 's/\.framework$//' | tr '\n' ' ')"
echo "smooly.app: $(du -sm "$app" | cut -f1) MB"
