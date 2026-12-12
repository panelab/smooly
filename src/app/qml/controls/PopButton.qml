import QtQuick
import QtQuick.Layouts
import Smooly

// A pop-up button: shows the current choice; a click opens the window's one shared
// ChoiceMenu (never one menu per control).
Rectangle {
    id: root
    property var model: []                 // list of strings
    property int currentIndex: 0
    property string displayText: (currentIndex >= 0 && currentIndex < model.length) ? model[currentIndex] : ""
    property int minWidth: 120
    signal activated(int index)

    implicitWidth: Math.max(minWidth, Math.min(300, txt.implicitWidth + 40))
    implicitHeight: 26
    radius: Theme.radius
    color: hover.hovered ? Theme.controlHi : Theme.control
    border.color: activeFocus ? Theme.accent : Theme.line
    border.width: 1
    opacity: enabled ? 1 : 0.45
    activeFocusOnTab: true

    function open() { choiceMenu.openFor(root, root.model, root.currentIndex, function (i) { root.activated(i) }) }
    Keys.onSpacePressed: open()
    Keys.onReturnPressed: open()

    Text {
        id: txt
        anchors.left: parent.left; anchors.leftMargin: 10
        anchors.right: chev.left; anchors.rightMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        text: root.displayText
        color: Theme.text
        font.pixelSize: Theme.fontSize
        elide: Text.ElideRight
    }
    Image {
        id: chev
        anchors.right: parent.right; anchors.rightMargin: 7
        anchors.verticalCenter: parent.verticalCenter
        width: 12; height: 12
        sourceSize: Qt.size(12 * Screen.devicePixelRatio, 12 * Screen.devicePixelRatio)
        source: Theme.icon("chevrons", Theme.text2)
    }
    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler { onTapped: { root.forceActiveFocus(); root.open() } }
}
