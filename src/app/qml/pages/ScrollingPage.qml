import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    Check {
        key: "scrollOn"
        text: "Smooth scrolling"
        caption: "Each notch of the wheel glides to a stop instead of jumping. Trackpads are smooth already; their settings are below."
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
    Check { key: "reverse"; text: "Reverse direction"; caption: "For the mouse wheel: content follows the wheel like a finger on a trackpad. The trackpad has its own setting below." }
    Check { key: "reverseH"; text: "Reverse sideways scrolling"; visible: !!S.horizontal || S.tilt === 0 }
    Divider {}

    SliderRow {
        key: "speedPx"; text: "Speed"; from: 30; to: 600; stepSize: 10
        format: function (v) { return (v / 120).toFixed(2) + "×" }
        caption: "How far one notch moves. 1× is the system's own distance."
    }
    Check {
        key: "slowPrecise"
        text: "Precision"
        caption: "Turn the wheel slowly to scroll precisely, without holding a key. Quick turns scroll as usual. Uses the Precise strength below."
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
    Choice { key: "modCmd"; text: "⌘ Command + wheel:"; minWidth: 190; visible: App.isMac }
    SliderRow {
        key: "turbo"; text: "Turbo strength"; from: 15; to: 80
        visible: S.modCtrl === 1 || S.modAlt === 1 || S.modCmd === 1
        format: function (v) { return (v / 10).toFixed(1) + "×" }
    }
    SliderRow {
        key: "precise"; text: "Precise strength"; from: 10; to: 80
        visible: S.modCtrl === 2 || S.modAlt === 2 || S.modCmd === 2 || !!S.slowPrecise
        format: function (v) { return (v / 100).toFixed(2) + "×" }
    }

    // The trackpad: smooth already, so no glide; its own direction and speed, and the same
    // keyboard modifiers, where the platform lets smooly change them.
    Divider {}
    SectionTitle { text: "Trackpad" }
    Choice {
        visible: App.caps.trackpadDir
        key: "tpDir"; text: "Direction:"; minWidth: 250
        caption: App.isMac ? "Separate from the mouse: macOS otherwise uses one Natural scrolling setting for both."
                           : "Sets the system's own touchpad setting, so it also applies when smooly isn't running."
    }
    SliderRow {
        visible: App.caps.trackpadSpeed
        key: "tpSpeed"; text: "Speed"; from: 25; to: 300; stepSize: 5
        format: function (v) { return Math.round(v) + "%" }
    }
    Check {
        visible: App.caps.trackpadMods
        key: "tpMods"
        text: "Use the keyboard modifiers on the trackpad too"
        caption: "Turbo, Precise, Scroll sideways and Smooth zoom work with two-finger scrolling as they do with the wheel."
    }
    Caption {
        Layout.fillWidth: true
        visible: !App.caps.trackpadMods && App.caps.trackpadHint !== ""
        text: App.caps.trackpadDir ? App.caps.trackpadHint
              : "smooly can't change touchpad scrolling here. " + App.caps.trackpadHint
    }

    Divider { visible: App.caps.logitech }
    Choice {
        visible: App.caps.logitech
        key: "smartShift"; text: "Logitech wheel mode:"; minWidth: 190
        caption: "Sets SmartShift on Logitech mice directly, without Logitech's software."
    }
}
