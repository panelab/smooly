import QtQuick
import Smooly

// A short message at the bottom of the window (button capture feedback, save errors).
Rectangle {
    id: root
    function show(t) { msg.text = t; root.opacity = 1; hideTimer.restart() }
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.bottom: parent.bottom
    anchors.bottomMargin: 16
    width: Math.min(parent.width - 40, msg.implicitWidth + 28)
    height: msg.implicitHeight + 14
    radius: 8
    color: Theme.dark ? "#f0f0f0" : "#2b2b2b"
    opacity: 0
    visible: opacity > 0
    z: 100
    Behavior on opacity { NumberAnimation { duration: 160 } }
    Text {
        id: msg
        anchors.centerIn: parent
        width: Math.min(implicitWidth, root.parent.width - 68)
        wrapMode: Text.Wrap
        color: Theme.dark ? "#1d1d1f" : "#f5f5f5"
        font.pixelSize: Theme.small + 0.5
    }
    // Runs only while a message is showing; stops itself.
    Timer { id: hideTimer; interval: 3500; onTriggered: root.opacity = 0 }
}
