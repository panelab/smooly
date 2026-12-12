import QtQuick
import Smooly

// Click, then press a key combination. Esc cancels.
Rectangle {
    id: root
    property string label: ""
    property bool listening: false
    signal captured(int packed)
    radius: Theme.radius
    color: Theme.control
    border.color: listening ? Theme.accent : Theme.line
    border.width: listening ? 2 : 1
    activeFocusOnTab: true
    Text {
        anchors.centerIn: parent
        text: root.listening ? "Press keys… (Esc cancels)" : root.label
        color: root.listening ? Theme.text2 : Theme.text
        font.pixelSize: Theme.fontSize
    }
    onActiveFocusChanged: if (!activeFocus) listening = false
    Keys.onPressed: function (e) {
        if (!root.listening) {
            if (e.key === Qt.Key_Space || e.key === Qt.Key_Return) { root.listening = true; e.accepted = true }
            return
        }
        e.accepted = true
        if (e.key === Qt.Key_Escape) { root.listening = false; return }
        if (App.isModifierKey(e.key)) return
        const packed = App.packKey(e.key, e.modifiers, e.nativeVirtualKey)
        if (packed !== 0) { root.listening = false; root.captured(packed) }
    }
    TapHandler { onTapped: { root.forceActiveFocus(); root.listening = true } }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
