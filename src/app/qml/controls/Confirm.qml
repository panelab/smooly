import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtQuick.Layouts
import Smooly

// The window's one yes/no sheet.
Popup {
    id: root
    property alias message: msg.text
    property string okText: qsTr("OK")
    property bool destructive: false
    property var onYes: null
    modal: true
    focus: true
    anchors.centerIn: parent
    width: Math.min(parent.width - 40, 380)
    padding: 18
    closePolicy: Popup.CloseOnEscape
    function ask(message, okText, destructive, cb) {
        root.message = message; root.okText = okText; root.destructive = destructive; root.onYes = cb
        open()
    }
    T.Overlay.modal: Rectangle { color: Theme.dark ? "#80000000" : "#40000000" }
    background: Rectangle { color: Theme.card; radius: 10; border.color: Theme.line }
    contentItem: ColumnLayout {
        spacing: 14
        Label2 { id: msg; Layout.fillWidth: true }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: 8
            Btn { text: qsTr("Cancel"); onClicked: root.close() }
            Btn {
                text: root.okText; primary: !root.destructive; danger: root.destructive
                onClicked: { const cb = root.onYes; root.close(); if (cb) cb() }
            }
        }
    }
}
