import QtQuick
import QtQuick.Layouts
import Smooly

// A checkbox with its label, and an optional caption underneath that lines up with the label.
// `key` binds it straight to a setting in S; or set `checked` and handle toggled().
Item {
    id: root
    property string key: ""
    property bool invert: false
    property bool checked: key !== "" ? (invert ? !S[key] : !!S[key]) : false
    property alias text: label.text
    property string caption: ""
    signal toggled(bool on)

    Layout.fillWidth: true
    implicitWidth: col.implicitWidth
    implicitHeight: col.implicitHeight
    opacity: enabled ? 1 : 0.45
    activeFocusOnTab: true

    function flip() {
        const on = !root.checked
        if (root.key !== "") S[root.key] = (root.invert ? !on : on) ? 1 : 0
        root.toggled(on)
    }
    Keys.onSpacePressed: flip()
    Accessible.role: Accessible.CheckBox
    Accessible.name: label.text
    Accessible.checkable: true
    Accessible.checked: checked
    // VoiceOver / Narrator "press" and "toggle" go through the setting like a click; left to
    // Qt they'd write `checked` directly, which saves nothing and breaks its binding.
    Accessible.onPressAction: flip()
    Accessible.onToggleAction: flip()

    ColumnLayout {
        id: col
        width: parent.width
        spacing: 3
        RowLayout {
            spacing: 8
            Rectangle {
                id: box
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 1
                implicitWidth: 16; implicitHeight: 16; radius: App.isMac ? 4 : 3
                color: root.checked ? Theme.accent : (press.pressed ? Theme.controlDown : Theme.control)
                border.color: root.checked ? Theme.accent : Theme.controlLine
                border.width: 1
                // Keyboard focus ring, outside the box so it shows on a checked box too.
                Rectangle {
                    visible: root.activeFocus
                    anchors.fill: parent; anchors.margins: -3
                    radius: parent.radius + 3
                    color: "transparent"; border.color: Theme.accent; border.width: 2; opacity: 0.6
                }
                Image {
                    anchors.centerIn: parent
                    visible: root.checked
                    width: 12; height: 12
                    sourceSize: Qt.size(12 * Screen.devicePixelRatio, 12 * Screen.devicePixelRatio)
                    source: Theme.icon("check", Theme.accentText)
                }
            }
            Text {
                id: label
                Layout.fillWidth: true
                color: Theme.text
                font.pixelSize: Theme.fontSize
                wrapMode: Text.Wrap
            }
        }
        Caption {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            visible: root.caption !== ""
            text: root.caption
        }
    }
    // Native checkboxes keep the arrow cursor and toggle on release inside.
    MouseArea {
        id: press
        anchors.fill: parent
        onClicked: { root.forceActiveFocus(); root.flip() }
    }
}
