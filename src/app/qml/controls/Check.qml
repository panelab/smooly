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

    ColumnLayout {
        id: col
        width: parent.width
        spacing: 3
        RowLayout {
            spacing: 8
            Rectangle {
                id: box
                implicitWidth: 16; implicitHeight: 16; radius: 4
                color: root.checked ? Theme.accent : Theme.control
                border.color: root.checked ? Theme.accent : (root.activeFocus ? Theme.accent : Theme.line)
                border.width: 1
                Text {
                    anchors.centerIn: parent
                    visible: root.checked
                    text: "✓"; color: Theme.accentText
                    font.pixelSize: 12; font.bold: true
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
    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: { root.forceActiveFocus(); root.flip() }
    }
}
