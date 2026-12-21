import QtQuick
import QtQuick.Layouts
import Smooly

// A pop-up button: shows the current choice; pressing it opens the window's one shared
// ChoiceMenu (never one menu per control). Like the platform's own control it opens on
// press, not on release. The arrow keys follow the platform too: on macOS they open the
// menu, elsewhere they step the choice in place, as a Windows or GTK combo box does.
Rectangle {
    id: root
    property var model: []                 // list of strings
    property int currentIndex: 0
    property bool activateCurrent: false
    property string displayText: (currentIndex >= 0 && currentIndex < model.length) ? model[currentIndex] : ""
    property int minWidth: 120
    property string label: ""              // what it chooses, for screen readers ("Theme:")
    signal activated(int index)

    implicitWidth: Math.max(minWidth, Math.min(300, txt.implicitWidth + 44))
    implicitHeight: Theme.controlHeight
    radius: Theme.radius
    color: press.pressed || choiceMenu.anchorItem === root ? Theme.controlDown
         : hover.hovered ? Theme.controlHi : Theme.control
    border.color: activeFocus ? Theme.accent : Theme.controlLine
    border.width: activeFocus ? 2 : 1
    opacity: enabled ? 1 : 0.45
    activeFocusOnTab: true
    Accessible.role: Accessible.ComboBox
    Accessible.name: label !== "" ? label + " " + displayText : displayText
    Accessible.onPressAction: open()

    function open() { choiceMenu.openFor(root, root.model, root.currentIndex, function (i) { if (root.activateCurrent || i !== root.currentIndex) root.activated(i) }) }
    function step(d) {               // skips entries this platform hides (empty strings)
        for (let i = currentIndex + d; i >= 0 && i < model.length; i += d)
            if (model[i] !== "") { activated(i); return }
    }
    Keys.onSpacePressed: open()
    Keys.onReturnPressed: open()
    Keys.onUpPressed: App.isMac ? open() : step(-1)
    Keys.onDownPressed: App.isMac ? open() : step(1)

    Text {
        id: txt
        anchors.left: parent.left; anchors.leftMargin: 10
        anchors.right: chevBox.left; anchors.rightMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        text: root.displayText
        color: Theme.text
        font.pixelSize: Theme.fontSize
        elide: Text.ElideRight
    }
    Rectangle {          // the chevron well: accent on macOS, plain elsewhere
        id: chevBox
        anchors.right: parent.right; anchors.rightMargin: 3
        anchors.verticalCenter: parent.verticalCenter
        width: 18; height: root.height - 6
        radius: Theme.radius - 2
        color: App.isMac && root.enabled ? Theme.accent : "transparent"
        Image {
            anchors.centerIn: parent
            width: 12; height: 12
            sourceSize: Qt.size(12 * Screen.devicePixelRatio, 12 * Screen.devicePixelRatio)
            source: Theme.icon("chevrons", App.isMac && root.enabled ? Theme.accentText : Theme.text2)
        }
    }
    HoverHandler { id: hover }
    // Opens on press. A quick click leaves the menu open; holding and dragging onto an
    // item, then letting go, picks it (the native pop-up gesture).
    MouseArea {
        id: press
        preventStealing: true
        anchors.fill: parent
        property real t0: 0
        property real sx: 0
        property real sy: 0
        property bool dragged: false
        onPressed: (m) => { root.forceActiveFocus(); t0 = Date.now(); sx = m.x; sy = m.y; dragged = false; root.open() }
        onPositionChanged: (m) => {
            if (!dragged && Math.abs(m.x - sx) + Math.abs(m.y - sy) > 4) dragged = true
            if (dragged && choiceMenu.opened) choiceMenu.dragOver(press, m.x, m.y)
        }
        onReleased: (m) => {
            if (choiceMenu.opened && (dragged || Date.now() - t0 > 500)) choiceMenu.releaseOn(press, m.x, m.y)
        }
    }
}
