import QtQuick
import Smooly

// A round icon-only button (remove "−", "…").
Rectangle {
    id: root
    property string glyph: "−"
    property string icon: ""
    property string tip: ""
    signal clicked()
    implicitWidth: 18; implicitHeight: 18; radius: 9
    color: hover.hovered ? Theme.text2 : Theme.selected
    Accessible.name: tip
    Accessible.role: Accessible.Button
    Accessible.onPressAction: root.clicked()
    // Reachable without a mouse, like Btn and PopButton.
    activeFocusOnTab: true
    border.color: Theme.accent; border.width: activeFocus ? 2 : 0
    Keys.onSpacePressed: root.clicked()
    Keys.onReturnPressed: root.clicked()
    Keys.onEnterPressed: root.clicked()
    Text {
        anchors.centerIn: parent
        visible: root.icon === ""
        text: root.glyph
        color: hover.hovered ? Theme.window : Theme.text
        font.pixelSize: 13; font.bold: true
    }
    Image {
        anchors.centerIn: parent
        visible: root.icon !== ""
        width: 12; height: 12
        sourceSize: Qt.size(12 * Screen.devicePixelRatio, 12 * Screen.devicePixelRatio)
        source: root.icon !== "" ? Theme.icon(root.icon, hover.hovered ? Theme.window : Theme.text) : ""
    }
    HoverHandler { id: hover }
    TapHandler { onTapped: root.clicked() }
}
