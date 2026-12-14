import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Smooly

// "Label  ───●────  value" bound to a setting. The engine reads the value live while
// dragging; the file is written once, after the drag (see Backend::touched).
ColumnLayout {
    id: root
    property string key: ""
    property alias text: label.text
    property string caption: ""
    property real from: 0
    property real to: 100
    property real stepSize: 1
    property var format: function (v) { return Math.round(v) }
    // Optional words under the two ends of the track ("Normal" ... "Large"), like macOS.
    property string minText: ""
    property string maxText: ""
    property alias pressed: slider.pressed
    signal moved(real v)
    Layout.fillWidth: true
    spacing: 3
    opacity: enabled ? 1 : 0.45

    RowLayout {
        spacing: 10
        Text { id: label; color: Theme.text; font.pixelSize: Theme.fontSize; Layout.preferredWidth: 150; wrapMode: Text.WordWrap }
        Slider {
            id: slider
            Layout.fillWidth: true
            implicitHeight: 24
            from: root.from; to: root.to; stepSize: root.stepSize
            snapMode: Slider.SnapAlways
            focusPolicy: Qt.StrongFocus
            value: root.key !== "" ? S[root.key] : 0
            onMoved: { if (root.key !== "") S[root.key] = Math.round(value); root.moved(value) }
            Accessible.name: label.text
            background: Rectangle {
                x: slider.leftPadding; y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: slider.availableWidth; height: 4; radius: 2
                color: Theme.track
                Rectangle { width: slider.visualPosition * parent.width; height: parent.height; radius: 2; color: root.enabled ? Theme.accent : Theme.text2 }
            }
            // A white knob with a hairline edge and a soft drop, like macOS and GNOME; on
            // Windows 11 it carries the accent dot that grows under the pointer.
            handle: Item {
                x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: 20; height: 20
                Rectangle { anchors.fill: parent; anchors.topMargin: 1; anchors.bottomMargin: -1; radius: 10; color: Theme.shadow; opacity: 0.25 }
                Rectangle {
                    anchors.fill: parent; radius: 10
                    color: Theme.knob
                    border.color: slider.visualFocus ? Theme.accent : Theme.controlLine
                    border.width: slider.visualFocus ? 2 : 1
                }
                Rectangle {
                    visible: App.platform === "Windows"
                    anchors.centerIn: parent
                    readonly property int d: slider.pressed ? 8 : slider.hovered ? 12 : 10
                    width: d; height: d; radius: d / 2
                    color: Theme.accent
                }
            }
        }
        Text {
            // The value sits right after the track (not in a far column).
            Layout.preferredWidth: 72
            Layout.leftMargin: 2
            color: Theme.text2; font.pixelSize: Theme.small
            text: root.format(slider.value)
        }
    }
    RowLayout {
        visible: root.minText !== "" || root.maxText !== ""
        spacing: 10
        Layout.topMargin: -2
        Item { Layout.preferredWidth: 150 }          // under the label column
        Text { color: Theme.text2; font.pixelSize: Theme.small; text: root.minText; Layout.leftMargin: 2 }
        Item { Layout.fillWidth: true }
        Text { color: Theme.text2; font.pixelSize: Theme.small; text: root.maxText; Layout.rightMargin: 2 }
        Item { Layout.preferredWidth: 72; Layout.leftMargin: 2 }   // under the value column
    }
    Caption { Layout.fillWidth: true; visible: root.caption !== ""; text: root.caption }
}
