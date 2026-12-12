import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    Check {
        key: "scrollOn"
        text: "Smooth scrolling"
        caption: "Each notch of the wheel glides to a stop instead of jumping. Touchpads, pens and touch screens are left alone."
    }
    ColumnLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 24
        spacing: Theme.rowGap
        enabled: !!S.scrollOn
        Choice { key: "smoothness"; text: "Smoothness:" }
        SliderRow {
            key: "glide"; text: "Glide"; from: 40; to: 250; stepSize: 5
            enabled: S.smoothness > 0
            format: function (v) { return Math.round(v) + "%" }
            caption: "Stretches or shortens how long a glide coasts."
        }
    }
    Check { key: "reverse"; text: "Reverse direction"; caption: "Content follows your finger, like on a touchpad. For mice; touchpads keep the system's own direction." }
    Check { key: "reverseH"; text: "Reverse sideways scrolling"; visible: !!S.horizontal || S.tilt === 0 }
    Divider {}

    SliderRow {
        key: "speedPx"; text: "Speed"; from: 30; to: 600; stepSize: 10
        format: function (v) { return (v / 120).toFixed(2) + "×" }
        caption: "How far one notch moves. 1× is the system's own distance."
    }
    SliderRow {
        key: "accelAmt"; text: "Acceleration"; from: 0; to: 40
        format: function (v) { return v === 0 ? "Off" : "+" + (v / 10).toFixed(1) + "×" }
        caption: "Scrolling fast for a while goes further. A single quick flick doesn't overshoot."
    }
    SliderRow {
        key: "accelRamp"; text: "Build-up"; from: 2; to: 12
        enabled: S.accelAmt > 0
        format: function (v) { return Math.round(v) + " notches" }
    }
    Divider {}

    Check {
        key: "stopRev"
        text: "Stop a glide by turning the wheel back"
        caption: "One notch the other way stops the glide dead, like resting a finger on a trackpad."
    }
    Check { key: "stopMove"; text: "Stop a glide when the mouse moves" }
    Divider {}

    Choice { key: "tilt"; text: "Tilt wheel / thumb wheel:"; minWidth: 170 }
    Choice { key: "hspeed"; text: "Sideways speed:" }
    Choice { key: "shiftHoriz"; text: "Shift + wheel:"; minWidth: 170; caption: "Scroll sideways while Shift is held." }
    Divider {}

    SectionTitle { text: "Keyboard modifiers" }
    Caption { Layout.fillWidth: true; text: "What the wheel does while a key is held. Native keeps the app's own meaning (Ctrl + wheel zooms in most apps)." }
    Choice { key: "modCtrl"; text: App.isMac ? "⌃ Control + wheel:" : "Ctrl + wheel:"; minWidth: 190 }
    Choice { key: "modAlt"; text: App.isMac ? "⌥ Option + wheel:" : "Alt + wheel:"; minWidth: 190 }
    SliderRow {
        key: "turbo"; text: "Turbo strength"; from: 15; to: 80
        visible: S.modCtrl === 1 || S.modAlt === 1
        format: function (v) { return (v / 10).toFixed(1) + "×" }
    }
    SliderRow {
        key: "precise"; text: "Precise strength"; from: 10; to: 80
        visible: S.modCtrl === 2 || S.modAlt === 2
        format: function (v) { return (v / 100).toFixed(2) + "×" }
    }

    Divider { visible: App.caps.logitech }
    Choice {
        visible: App.caps.logitech
        key: "smartShift"; text: "Logitech wheel mode:"; minWidth: 190
        caption: "Sets SmartShift on Logitech mice directly, without Logitech's software."
    }
}
