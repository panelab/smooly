import QtQuick
import Smooly

// A short notice that floats near the top of the window: a title (part of it may be <b>bold</b>)
// and an optional explanation under it, as "title\nexplanation". It fades in, stays a few
// seconds and fades out; a new message replaces the one showing.
Item {
    id: root
    function show(t) {
        const i = String(t).indexOf("\n")
        title.text = i < 0 ? t : t.slice(0, i)
        sub.text = i < 0 ? "" : t.slice(i + 1)
        root.opacity = 1
        hideTimer.restart()
    }
    anchors.horizontalCenter: parent.horizontalCenter
    y: 96
    width: Math.min(parent.width - 48, Math.max(title.implicitWidth, sub.visible ? sub.implicitWidth : 0) + 40)
    height: col.implicitHeight + 22
    opacity: 0
    visible: opacity > 0
    z: 100
    Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
    Accessible.role: Accessible.AlertMessage
    Accessible.name: title.text.replace(/<[^>]*>/g, "") + (sub.text ? ". " + sub.text : "")

    // Soft two-step shadow, then the card (plain rectangles: no effect pass).
    Rectangle { anchors.fill: parent; anchors.margins: -3; anchors.topMargin: 0; radius: 15; color: Theme.shadow; opacity: Theme.dark ? 0.35 : 0.08 }
    Rectangle { anchors.fill: parent; anchors.margins: -1; radius: 13; color: Theme.shadow; opacity: Theme.dark ? 0.4 : 0.10 }
    Rectangle { anchors.fill: parent; radius: 12; color: Theme.menu; border.color: Theme.menuLine; border.width: 1 }

    Column {
        id: col
        anchors.centerIn: parent
        width: parent.width - 32
        spacing: 3
        Text {
            id: title
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            textFormat: Text.StyledText
            wrapMode: Text.Wrap
            color: Theme.text
            font.pixelSize: Theme.fontSize + 1
        }
        Text {
            id: sub
            visible: text !== ""
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.text2
            font.pixelSize: Theme.small
        }
    }
    // Runs only while a message is showing; stops itself.
    Timer { id: hideTimer; interval: 3500; onTriggered: root.opacity = 0 }
}
