import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    // Pointer speed is the OS's own setting on Windows; on Linux and macOS the desktop
    // already does it well, so the page says where to find it instead.
    Caption {
        visible: !App.caps.pointerSpeed
        Layout.fillWidth: true
        text: App.isMac ? "Pointer speed and acceleration live in System Settings › Mouse."
                        : "Pointer speed and acceleration are your desktop's setting (on Hyprland: <i>input { sensitivity, accel_profile }</i>)."
    }
    SliderRow {
        visible: App.caps.pointerSpeed
        enabled: !S.curve
        key: "pointerSpeed"; text: "Pointer speed"; from: 0; to: 20
        format: function (v) { return v === 0 ? "System" : Math.round(v) + " / 20" }
        caption: "0 leaves the system's own speed alone."
        onMoved: function (v) { App.previewPointerSpeed(Math.round(v)) }
    }
    Check {
        visible: App.caps.pointerSpeed
        enabled: !S.curve
        key: "noAccel"
        text: "Linear movement"
        caption: "Turns off Windows' “Enhance pointer precision”: the same hand distance always moves the pointer the same amount."
    }
    Divider { visible: App.caps.pointerCurve }
    Check {
        visible: App.caps.pointerCurve
        key: "curve"
        text: "Custom acceleration curve"
        caption: App.platform === "Linux"
                 ? "smooly applies its own curve from the mouse's counts. Set your desktop's acceleration profile to flat, or the two curves stack."
                 : "smooly applies its own curve from the mouse's counts. Games that lock the pointer get raw movement."
    }
    ColumnLayout {
        visible: App.caps.pointerCurve && !!S.curve
        Layout.fillWidth: true
        Layout.leftMargin: 24
        spacing: Theme.rowGap
        SliderRow { key: "curveSens"; text: "Sensitivity"; from: 2; to: 30; format: function (v) { return (v / 10).toFixed(1) + "×" } }
        SliderRow { key: "curveAccel"; text: "Acceleration"; from: 0; to: 50; format: function (v) { return (v / 100).toFixed(2) } }
        SliderRow { key: "curveCap"; text: "Top speed"; from: 10; to: 60; format: function (v) { return (v / 10).toFixed(1) + "×" } }
        SliderRow { key: "curveOffset"; text: "Starts at"; from: 0; to: 10; format: function (v) { return Math.round(v) + " counts/ms" } }
    }

    Divider { visible: App.caps.shake }
    Check {
        visible: App.caps.shake
        key: "shake"
        text: "Shake to find the pointer"
        caption: "Wiggle the mouse and the pointer grows so it's easy to spot, then eases back."
    }
    ColumnLayout {
        visible: App.caps.shake && !!S.shake
        Layout.leftMargin: 24
        spacing: Theme.rowGap
        Choice { key: "shakeSens"; text: "Sensitivity:" }
        SliderRow {
            key: "shakeZoom"; text: "Grows to"; from: 150; to: 500; stepSize: 10
            minText: "1.5×"; maxText: "5×"
            format: function (v) { return (v / 100).toFixed(1).replace(/\.0$/, "") + "×" }
        }
        Check {
            visible: App.caps.shakeBlur
            enabled: !!S.shake
            key: "shakeBlur"
            text: "Motion blur while shaking"
            caption: "Fading copies trail behind the grown pointer as it moves."
        }
    }

    Divider { visible: App.caps.cursorThemes }
    SectionTitle { visible: App.caps.cursorThemes; text: "Cursor" }
    RowLayout {
        visible: App.caps.cursorThemes
        spacing: 10
        Label2 { text: "Theme:" }
        PopButton {
            id: themeBtn
            minWidth: 180
            property var themes: App.cursorThemesRevision >= 0 && App.caps.cursorThemes ? App.cursorThemes() : []
            model: themes
            currentIndex: Math.max(0, themes.indexOf(App.cursorTheme === "" ? themes[0] : App.cursorTheme))
            onActivated: function (i) { App.cursorTheme = themes[i] }
        }
        Btn {
            text: "Add cursor pack…"
            onClicked: App.addCursorPack()
        }
    }
    Caption {
        visible: App.caps.cursorThemes && App.cursorWork !== ""
        Layout.fillWidth: true
        text: App.cursorWork
    }
    Caption {
        visible: App.caps.cursorThemes
        Layout.fillWidth: true
        text: "Add any Windows cursor pack (a folder of .cur and .ani files) you've downloaded. smooly lists it here"
              + (App.platform === "Linux" ? " and converts it for your desktop." : ".")
    }
    SliderRow {
        visible: App.caps.cursorThemes
        key: "cursorScale"; text: "Pointer size"; from: 50; to: 400; stepSize: 5
        minText: "Small"; maxText: "Large"
        format: function (v) { return Math.round(v) === 100 ? "Normal" : (v / 100).toFixed(2).replace(/0$/, "") + "×" }
        caption: "Cursors are drawn from vector art, so every size stays sharp."
    }

    Divider { visible: App.platform === "Windows" }
    Choice {
        key: "altDrag"
        text: App.isMac ? "⌥ Option + left drag:" : "Alt + left drag:"
        visible: App.platform === "Windows"
        caption: "Drag any window from anywhere inside it, like on Linux desktops."
    }
}
