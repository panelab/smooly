import QtQuick
import QtQuick.Layouts
import Smooly

// "Label:  [ value ⌃⌄ ]" bound to a setting in S, with an optional caption.
ColumnLayout {
    id: root
    property string key: ""
    property alias text: label.text
    property string caption: ""
    property var model: key !== "" ? App.choices(key) : []
    property int minWidth: 120
    signal activated(int index)
    property int currentIndex: key !== "" ? S[key] : 0
    Layout.fillWidth: true
    spacing: 3
    opacity: enabled ? 1 : 0.45

    RowLayout {
        spacing: 10
        // Wraps rather than pushing the button off the page: a long translated label
        // ("Molette inclinable / molette de pouce :") at the narrowest window.
        Text {
            id: label; color: Theme.text; font.pixelSize: Theme.fontSize
            Layout.maximumWidth: Math.max(80, root.width - root.minWidth - 30)
            wrapMode: Text.WordWrap
        }
        PopButton {
            model: root.model
            label: root.text
            currentIndex: root.currentIndex
            minWidth: root.minWidth
            onActivated: function (i) { if (root.key !== "") S[root.key] = i; root.activated(i) }
        }
    }
    Caption { Layout.fillWidth: true; visible: root.caption !== ""; text: root.caption }
}
