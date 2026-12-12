import QtQuick
import Smooly

// The big on/off switch (master toggle).
Rectangle {
    id: root
    property bool checked: false
    signal toggled(bool on)
    implicitWidth: 38; implicitHeight: 22; radius: 11
    color: checked ? Theme.accent : Theme.selected
    activeFocusOnTab: true
    border.width: activeFocus ? 2 : 0
    border.color: Qt.lighter(Theme.accent, 1.3)
    Behavior on color { ColorAnimation { duration: 120 } }
    Rectangle {
        width: 18; height: 18; radius: 9
        y: 2; x: root.checked ? root.width - width - 2 : 2
        color: "#ffffff"
        Behavior on x { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
    }
    Keys.onSpacePressed: root.toggled(!root.checked)
    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.toggled(!root.checked) }
}
