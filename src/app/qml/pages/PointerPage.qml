import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    // Pointer speed is the OS's own setting on Windows; on Linux and macOS the desktop
    // already does it well, so the page says where to find it instead.
    Caption {
        visible: !App.caps.pointerSpeed
        Layout.fillWidth: true
        text: App.isMac ? qsTr("Pointer speed and acceleration live in System Settings › Mouse.")
                        : qsTr("Pointer speed and acceleration are your desktop's setting (on Hyprland: <i>input { sensitivity, accel_profile }</i>).")
    }
    SliderRow {
        visible: App.caps.pointerSpeed
        enabled: !S.curve
        key: "pointerSpeed"; text: qsTr("Pointer speed"); from: 0; to: 20
        format: function (v) { return v === 0 ? qsTr("System") : Math.round(v) + " / 20" }
        caption: qsTr("0 leaves the system's own speed alone.")
        onMoved: function (v) { App.previewPointerSpeed(Math.round(v)) }
    }
    Check {
        visible: App.caps.pointerSpeed
        enabled: !S.curve
        key: "noAccel"
        text: qsTr("Linear movement")
        caption: qsTr("Turns off Windows' “Enhance pointer precision”: the same hand distance always moves the pointer the same amount.")
    }
    Divider { visible: App.caps.pointerCurve }
    Check {
        visible: App.caps.pointerCurve
        key: "curve"
        text: qsTr("Custom acceleration curve")
        caption: App.platform === "Linux"
                 ? qsTr("smooly applies its own curve from the mouse's counts. Set your desktop's acceleration profile to flat, or the two curves stack.")
                 : qsTr("smooly applies its own curve from the mouse's counts. Games that lock the pointer get raw movement.")
    }
    ColumnLayout {
        visible: App.caps.pointerCurve && !!S.curve
        Layout.fillWidth: true
        Layout.leftMargin: 24
        spacing: Theme.rowGap
        SliderRow { key: "curveSens"; text: qsTr("Sensitivity"); from: 2; to: 30; format: function (v) { return (v / 10).toFixed(1) + "×" } }
        SliderRow { key: "curveAccel"; text: qsTr("Acceleration"); from: 0; to: 50; format: function (v) { return (v / 100).toFixed(2) } }
        SliderRow { key: "curveCap"; text: qsTr("Top speed"); from: 10; to: 60; format: function (v) { return (v / 10).toFixed(1) + "×" } }
        SliderRow { key: "curveOffset"; text: qsTr("Starts at"); from: 0; to: 10; format: function (v) { return qsTr("%1 counts/ms").arg(Math.round(v)) } }
    }

    Divider { visible: App.caps.shake }
    Check {
        visible: App.caps.shake
        key: "shake"
        text: qsTr("Shake to find the pointer")
        caption: qsTr("Wiggle the mouse and the pointer grows so it's easy to spot, then eases back.")
    }
    ColumnLayout {
        visible: App.caps.shake && !!S.shake
        Layout.leftMargin: 24
        spacing: Theme.rowGap
        Choice { key: "shakeSens"; text: qsTr("Sensitivity:") }
        SliderRow {
            key: "shakeZoom"; text: qsTr("Grows to"); from: 150; to: 500; stepSize: 10
            minText: "1.5×"; maxText: "5×"
            format: function (v) { return (v / 100).toFixed(1).replace(/\.0$/, "") + "×" }
        }
        Check {
            visible: App.caps.shakeBlur
            enabled: !!S.shake
            key: "shakeBlur"
            text: qsTr("Motion blur while shaking")
            caption: qsTr("Fading copies trail behind the grown pointer as it moves.")
        }
    }

    Divider { visible: App.caps.cursorThemes }
    SectionTitle { visible: App.caps.cursorThemes; text: qsTr("Cursor") }
    RowLayout {
        visible: App.caps.cursorThemes
        spacing: 10
        Label2 { text: qsTr("Theme:") }
        PopButton {
            id: themeBtn
            minWidth: 180
            label: qsTr("Theme:")
            property var themes: App.cursorThemesRevision >= 0 && App.caps.cursorThemes ? App.cursorThemes() : []
            model: App.cursorThemeLabels(themes)
            displayText: themes[currentIndex] || ""
            currentIndex: Math.max(0, themes.indexOf(App.pendingTheme || App.cursorTheme || themes[0]))
            activateCurrent: true
            onActivated: function (i) { App.cursorTheme = themes[i] }
        }
        Btn {
            text: qsTr("Add cursor pack…")
            onClicked: App.addCursorPack()
        }
    }
    Caption {
        visible: App.caps.cursorThemes
        Layout.fillWidth: true
        text: App.cursorWork || qsTr("Choose a theme or add a folder of .cur and .ani files.")
    }
    SliderRow {
        visible: App.caps.cursorThemes
        key: "cursorScale"; text: qsTr("Pointer size"); from: 50; to: 400; stepSize: 5
        minText: qsTr("Small"); maxText: qsTr("Large")
        format: function (v) { return Math.round(v) === 100 ? qsTr("Normal") : (v / 100).toFixed(2).replace(/0$/, "") + "×" }
        caption: qsTr("Vector themes scale with your pointer size.")
    }

    Divider { visible: App.platform === "Windows" }
    Choice {
        key: "altDrag"
        text: App.isMac ? qsTr("⌥ Option + left drag:") : qsTr("Alt + left drag:")
        visible: App.platform === "Windows"
        caption: qsTr("Drag any window from anywhere inside it, like on Linux desktops.")
    }
}
