import QtQuick
import QtQuick.Controls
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
    property alias pressed: slider.pressed
    signal moved(real v)
    Layout.fillWidth: true
    spacing: 3
    opacity: enabled ? 1 : 0.45

    RowLayout {
        spacing: 10
        Text { id: label; color: Theme.text; font.pixelSize: Theme.fontSize; Layout.preferredWidth: 150; elide: Text.ElideRight }
        Slider {
            id: slider
            Layout.fillWidth: true
            from: root.from; to: root.to; stepSize: root.stepSize
            snapMode: Slider.SnapAlways
            value: root.key !== "" ? S[root.key] : 0
            onMoved: { if (root.key !== "") S[root.key] = Math.round(value); root.moved(value) }
            background: Rectangle {
                x: slider.leftPadding; y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: slider.availableWidth; height: 4; radius: 2
                color: Theme.selected
                Rectangle { width: slider.visualPosition * parent.width; height: parent.height; radius: 2; color: Theme.accent }
            }
            handle: Rectangle {
                x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: 16; height: 16; radius: 8
                color: "#ffffff"
                border.color: slider.activeFocus ? Theme.accent : Theme.line
            }
        }
        Text {
            Layout.preferredWidth: 64
            horizontalAlignment: Text.AlignRight
            color: Theme.text2; font.pixelSize: Theme.small
            text: root.format(slider.value)
        }
    }
    Caption { Layout.fillWidth: true; visible: root.caption !== ""; text: root.caption }
}
