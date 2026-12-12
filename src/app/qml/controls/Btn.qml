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
    implicitHeight: Theme.controlHeight
    radius: Theme.radius
    color: primary ? (tap.pressed ? Qt.darker(Theme.accent, 1.12) : Theme.accent)
                   : (tap.pressed ? Theme.controlDown : hover.hovered ? Theme.controlHi : Theme.control)
    border.color: activeFocus ? Theme.accent : (primary ? Theme.accent : Theme.controlLine)
    border.width: activeFocus && !primary ? 2 : 1
    Accessible.role: Accessible.Button
    Accessible.name: t.text
    Accessible.onPressAction: root.clicked()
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
    HoverHandler { id: hover }
    Rectangle {          // raised edge, as native push buttons have
        visible: !root.primary && !root.activeFocus
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: root.radius; rightMargin: root.radius }
        height: 1
        color: Theme.controlShade
    }
    TapHandler { id: tap; onTapped: { root.forceActiveFocus(); root.clicked() } }
}
