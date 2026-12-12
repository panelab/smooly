import QtQuick
import Smooly

// A small notice that rises from the bottom edge of the window, clear of what the pointer is
// working on (the capture field, the tables). Messages read "kind|title\nexplanation": kind
// is ok (green tick), info (blue i) or warn (amber !), the title may bold a part with <b>,
// the explanation is optional. It always leaves by itself after long enough to read (longer
// text stays longer), wherever the pointer is; a click dismisses it sooner. A new message
// replaces the one showing.
Item {
    id: root
    property string kind: "info"

    function show(t) {
        t = String(t)
        const bar = t.indexOf("|")
        if (bar > 0 && bar < 6) { kind = t.slice(0, bar); t = t.slice(bar + 1) } else kind = "info"
        const nl = t.indexOf("\n")
        title.text = nl < 0 ? t : t.slice(0, nl)
        sub.text = nl < 0 ? "" : t.slice(nl + 1)
        const chars = title.text.replace(/<[^>]*>/g, "").length + sub.text.length
        hideTimer.interval = Math.max(2200, Math.min(5000, 1400 + chars * 40))
        leave.stop()
        if (!shown) { enter.restart() } else { pulse.restart() }
        shown = true
        hideTimer.restart()
    }
    function hide() { if (shown) { shown = false; hideTimer.stop(); leave.restart() } }

    property bool shown: false
    readonly property color tint: kind === "ok" ? Theme.success : kind === "warn" ? Theme.caution : Theme.accent

    property real lift: 0      // the entrance slides this to 0
    anchors.horizontalCenter: parent.horizontalCenter
    y: parent.height - height - 18 + lift
    width: Math.min(parent.width - 48, 420, 24 + 20 + 10 + Math.max(mTitle.implicitWidth, sub.visible ? mSub.implicitWidth : 0) + 2)
    height: row.implicitHeight + 16
    opacity: 0
    scale: 0.96
    visible: opacity > 0
    z: 100
    Accessible.role: Accessible.AlertMessage
    Accessible.name: title.text.replace(/<[^>]*>/g, "") + (sub.text ? ". " + sub.text : "")

    // Drops in with a little give, leaves quietly; the same message again nudges it.
    ParallelAnimation {
        id: enter
        NumberAnimation { target: root; property: "opacity"; from: 0; to: 1; duration: 160; easing.type: Easing.OutCubic }
        NumberAnimation { target: root; property: "scale"; from: 0.94; to: 1; duration: 240; easing.type: Easing.OutBack; easing.overshoot: 1.6 }
        NumberAnimation { target: root; property: "lift"; from: 12; to: 0; duration: 240; easing.type: Easing.OutCubic }
    }
    SequentialAnimation {
        id: pulse
        NumberAnimation { target: root; property: "scale"; to: 1.03; duration: 90; easing.type: Easing.OutCubic }
        NumberAnimation { target: root; property: "scale"; to: 1; duration: 160; easing.type: Easing.OutCubic }
    }
    ParallelAnimation {
        id: leave
        NumberAnimation { target: root; property: "opacity"; to: 0; duration: 180; easing.type: Easing.InCubic }
        NumberAnimation { target: root; property: "scale"; to: 0.97; duration: 180; easing.type: Easing.InCubic }
    }

    // Soft layered shadow, then the card, with a hairline in the kind's colour on top.
    Rectangle { anchors.fill: parent; anchors.margins: -4; anchors.topMargin: -1; radius: 14; color: Theme.shadow; opacity: Theme.dark ? 0.22 : 0.05 }
    Rectangle { anchors.fill: parent; anchors.margins: -2; anchors.topMargin: 0; radius: 12; color: Theme.shadow; opacity: Theme.dark ? 0.30 : 0.07 }
    Rectangle { anchors.fill: parent; anchors.margins: -1; radius: 11; color: Theme.shadow; opacity: Theme.dark ? 0.40 : 0.08 }
    Rectangle {
        anchors.fill: parent; radius: 10
        color: Theme.menu
        border.color: Theme.menuLine; border.width: 1
    }

    Row {
        id: row
        anchors.verticalCenter: parent.verticalCenter
        x: 12
        width: parent.width - 24
        spacing: 10
        Rectangle {               // the badge: what kind of notice this is, at a glance
            id: badge
            width: 20; height: 20; radius: 10
            anchors.verticalCenter: parent.verticalCenter
            color: root.tint
            Image {
                anchors.centerIn: parent
                width: 12; height: 12
                sourceSize: Qt.size(12 * Screen.devicePixelRatio, 12 * Screen.devicePixelRatio)
                source: Theme.icon(root.kind === "ok" ? "check" : root.kind === "warn" ? "warn" : "infoi", "#ffffff")
            }
        }
        Column {
            width: row.width - badge.width - row.spacing
            anchors.verticalCenter: parent.verticalCenter
            spacing: 1
            Text {
                id: title
                width: parent.width
                textFormat: Text.StyledText
                wrapMode: Text.Wrap
                color: Theme.text
                font.pixelSize: Theme.fontSize
            }
            Text {
                id: sub
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
                color: Theme.text2
                font.pixelSize: Theme.small
                lineHeight: 1.1
            }
        }
    }

    // Unwrapped copies, only measured: the card fits short notices and wraps long ones.
    Text { id: mTitle; visible: false; text: title.text; textFormat: Text.StyledText; font.pixelSize: Theme.fontSize }
    Text { id: mSub; visible: false; text: sub.text; font.pixelSize: Theme.small }
    TapHandler { onTapped: root.hide() }
    // Runs only while a notice is showing; stops itself.
    Timer { id: hideTimer; onTriggered: root.hide() }
}
