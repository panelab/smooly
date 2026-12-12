pragma Singleton
import QtQuick

// One palette for light and dark, following the system. Colours are semantic: the accent
// marks what is on or selected, red only what removes something.
QtObject {
    readonly property bool dark: App.dark
    readonly property color window:    dark ? "#1e1e1e" : "#ececec"
    readonly property color toolbar:   dark ? "#2a2a2a" : "#e3e3e3"
    readonly property color card:      dark ? "#262626" : "#f6f6f6"
    readonly property color cardAlt:   dark ? "#2c2c2c" : "#ffffff"
    readonly property color header:    dark ? "#323232" : "#e6e6e6"
    readonly property color control:   dark ? "#3a3a3a" : "#ffffff"
    readonly property color controlHi: dark ? "#454545" : "#f2f2f2"
    readonly property color line:      dark ? "#3d3d3d" : "#d2d2d2"
    readonly property color text:      dark ? "#ececec" : "#1d1d1f"
    readonly property color text2:     dark ? "#9a9a9a" : "#6e6e73"
    readonly property color accent:    dark ? "#3d8bff" : "#0a66e8"
    readonly property color accentText: "#ffffff"
    readonly property color selected:  dark ? "#3a3a3a" : "#d6d6d6"
    readonly property color danger:    dark ? "#ff6961" : "#d70015"

    // Type scale, whole pixels only so hinted text stays crisp: body 13 everywhere (the macOS
    // standard), captions 11 on macOS like its own settings and 12 elsewhere, where Segoe UI
    // and Inter get hard to read below that.
    readonly property int fontSize: 13
    readonly property int small: App.isMac ? 11 : 12
    readonly property int title: 14
    readonly property int pad: 22
    readonly property int radius: 6
    readonly property int rowGap: 14

    // Icon source: painted by the C++ provider in the colour asked for.
    function icon(name, color) { return "image://icon/" + name + "?c=" + String(color).replace("#", "") }
}
