import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    ScrollPreview {}
    Divider {}
    Check {
        key: "scrollOn"
        text: qsTr("Smooth scrolling")
        caption: qsTr("Each notch of the wheel glides to a stop instead of jumping. Trackpads are smooth already; their settings are below.")
    }
    ColumnLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 24
        spacing: Theme.rowGap
        enabled: !!S.scrollOn
        Choice { key: "smoothness"; text: qsTr("Smoothness:") }
        SliderRow {
            key: "glide"; text: qsTr("Glide"); from: 40; to: 250; stepSize: 5
            enabled: S.smoothness > 0
            format: function (v) { return Math.round(v) + "%" }
            caption: qsTr("Stretches or shortens how long a glide coasts.")
        }
    }
    Check { key: "reverse"; text: qsTr("Reverse direction"); caption: qsTr("For the mouse wheel: content follows the wheel like a finger on a trackpad. The trackpad has its own setting below.") }
    Check { key: "reverseH"; text: qsTr("Reverse sideways scrolling"); visible: !!S.horizontal || S.tilt === 0 }
    Divider {}

    SliderRow {
        key: "speedPx"; text: qsTr("Speed"); from: 30; to: 600; stepSize: 10
        format: function (v) { return (v / 120).toFixed(2) + "×" }
        caption: qsTr("How far one notch moves. 1× is the system's own distance.")
    }
    Check {
        key: "slowPrecise"
        text: qsTr("Precision")
        caption: qsTr("Turn the wheel slowly to scroll precisely, without holding a key. Quick turns scroll as usual. Uses the Precise strength below.")
    }
    SliderRow {
        key: "accelAmt"; text: qsTr("Acceleration"); from: 0; to: 40
        format: function (v) { return v === 0 ? qsTr("Off") : "+" + (v / 10).toFixed(1) + "×" }
        caption: qsTr("Scrolling fast for a while goes further. A single quick flick doesn't overshoot.")
    }
    SliderRow {
        key: "accelRamp"; text: qsTr("Build-up"); from: 2; to: 12
        enabled: S.accelAmt > 0
        format: function (v) { return qsTr("%1 notches").arg(Math.round(v)) }
    }
    Divider {}

    Check {
        key: "stopRev"
        text: qsTr("Stop a glide by turning the wheel back")
        caption: qsTr("One notch the other way stops the glide dead, like resting a finger on a trackpad.")
    }
    Check { key: "stopMove"; text: qsTr("Stop a glide when the mouse moves") }
    Divider {}

    Choice { key: "tilt"; text: qsTr("Tilt wheel / thumb wheel:"); minWidth: 170 }
    Choice { key: "hspeed"; text: qsTr("Sideways speed:") }
    Choice { key: "shiftHoriz"; text: qsTr("Shift + wheel:"); minWidth: 170; caption: qsTr("Scroll sideways while Shift is held.") }
    Divider {}

    SectionTitle { text: qsTr("Keyboard modifiers") }
    Caption { Layout.fillWidth: true; text: qsTr("Hold a key while turning the wheel. Click a box, then press the key that should do it. A key with nothing here keeps the app's own meaning (%1 + wheel zooms in many apps).").arg(App.isMac ? "⌘" : "Ctrl") }
    ModifierKeys {}
    SliderRow {
        key: "zoomSpeed"; text: qsTr("Zoom sensitivity"); from: 10; to: 200; stepSize: 5
        format: function (v) { return Math.round(v) + "%" }
        caption: qsTr("Applies to Smooth zoom, not native zoom.")
    }
    SliderRow {
        key: "turbo"; text: qsTr("Turbo strength"); from: 15; to: 80
        visible: S.modCtrl === 1 || S.modAlt === 1 || S.modCmd === 1
        format: function (v) { return (v / 10).toFixed(1) + "×" }
    }
    SliderRow {
        key: "precise"; text: qsTr("Precise strength"); from: 10; to: 80
        visible: S.modCtrl === 2 || S.modAlt === 2 || S.modCmd === 2 || !!S.slowPrecise
        format: function (v) { return (v / 100).toFixed(2) + "×" }
    }

    // The trackpad: smooth already, so no glide; its own direction and speed, and the same
    // keyboard modifiers, where the platform lets smooly change them.
    Divider {}
    SectionTitle { text: qsTr("Trackpad") }
    Choice {
        visible: App.caps.trackpadDir
        key: "tpDir"; text: qsTr("Direction:"); minWidth: 250
        caption: App.isMac ? qsTr("Separate from the mouse: macOS otherwise uses one Natural scrolling setting for both.")
                           : qsTr("Sets the system's own touchpad setting, so it also applies when smooly isn't running.")
    }
    SliderRow {
        visible: App.caps.trackpadSpeed
        key: "tpSpeed"; text: qsTr("Speed"); from: 25; to: 300; stepSize: 5
        format: function (v) { return Math.round(v) + "%" }
    }
    Check {
        visible: App.caps.trackpadMods
        key: "tpMods"
        text: qsTr("Use the keyboard modifiers on the trackpad too")
        caption: qsTr("The keyboard modifiers above work with two-finger scrolling as they do with the wheel.")
    }
    Caption {
        Layout.fillWidth: true
        visible: !App.caps.trackpadMods && App.caps.trackpadHint !== ""
        text: App.caps.trackpadDir ? App.caps.trackpadHint
              : qsTr("smooly can't change touchpad scrolling here. %1").arg(App.caps.trackpadHint)
    }

    Divider { visible: App.caps.logitech }
    Choice {
        visible: App.caps.logitech
        key: "smartShift"; text: qsTr("Logitech wheel mode:"); minWidth: 190
        caption: qsTr("Sets SmartShift on Logitech mice directly, without Logitech's software.")
    }
}
