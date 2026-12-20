import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtQuick.Layouts
import Smooly

// The window's one text-entry sheet (new profile, rename, add a rule, text for an action).
Popup {
    id: root
    property alias title: titleText.text
    property alias label: hint.text
    property var onDone: null
    modal: true
    focus: true
    anchors.centerIn: parent
    width: Math.min(parent.width - 40, 380)
    padding: 18
    closePolicy: Popup.CloseOnEscape

    function ask(title, label, initial, cb) {
        root.title = title
        root.label = label
        field.text = initial || ""
        root.onDone = cb
        open()
        field.selectAll()
        field.forceActiveFocus()
    }
    function accept() {
        const cb = root.onDone, t = field.text
        close()
        if (cb) cb(t)
    }

    T.Overlay.modal: Rectangle { color: Theme.dark ? "#80000000" : "#40000000" }
    background: Rectangle { color: Theme.card; radius: 10; border.color: Theme.line }

    contentItem: ColumnLayout {
        spacing: 10
        Text { id: titleText; color: Theme.text; font.pixelSize: Theme.title; font.weight: Font.DemiBold }
        Caption { id: hint; Layout.fillWidth: true }
        TextField {
            id: field
            Layout.fillWidth: true
            color: Theme.text
            selectByMouse: true
            font.pixelSize: Theme.fontSize
            background: Rectangle { radius: Theme.radius; color: Theme.control; border.color: field.activeFocus ? Theme.accent : Theme.line }
            onAccepted: root.accept()
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: 8
            Btn { text: qsTr("Cancel"); onClicked: root.close() }
            Btn { text: qsTr("OK"); primary: true; onClicked: root.accept() }
        }
    }
}
