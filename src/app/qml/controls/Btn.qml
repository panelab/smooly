import QtQuick
import Smooly

// A small push button ("Options…", "Restore Defaults…").
Rectangle {
    id: root
    property alias text: t.text
    property bool danger: false
    property bool primary: false
    signal clicked()
    implicitWidth: t.implicitWidth + 24
    implicitHeight: 26
    radius: Theme.radius
    color: primary ? Theme.accent : (hover.hovered ? Theme.controlHi : Theme.control)
    border.color: activeFocus ? Theme.accent : (primary ? Theme.accent : Theme.line)
    opacity: enabled ? 1 : 0.45
    activeFocusOnTab: true
    Keys.onSpacePressed: root.clicked()
    Keys.onReturnPressed: root.clicked()
    Text {
        id: t
        anchors.centerIn: parent
        color: root.primary ? Theme.accentText : (root.danger ? Theme.danger : Theme.text)
        font.pixelSize: Theme.fontSize
    }
    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler { onTapped: { root.forceActiveFocus(); root.clicked() } }
}
