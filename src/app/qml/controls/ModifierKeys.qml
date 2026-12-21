import QtQuick
import QtQuick.Layouts
import Smooly

// Keyboard modifiers, one tile per thing the wheel can do: click a tile, then press the key
// that should do it while the wheel turns. One key per action; the ⓧ takes the key away.
// The settings behind it are per key (modCtrl / modAlt / modCmd: an index into kModActions,
// shiftHoriz for Shift), so this only translates between "action -> key" and "key -> action".
GridLayout {
    id: root
    Layout.alignment: Qt.AlignHCenter
    Layout.topMargin: 4
    columns: 2                      // the window is never narrower than 520 px
    columnSpacing: 56
    rowSpacing: 14

    // kModActions ids: 1 Turbo · 2 Precise · 3 Scroll sideways · 4 Page by page · 5 Smooth zoom
    readonly property var actions: [
        { id: 3, name: qsTr("Scroll horizontally") }, { id: 5, name: qsTr("Zoom in or out") },
        { id: 1, name: qsTr("Scroll swiftly") },      { id: 2, name: qsTr("Scroll precisely") },
        { id: 4, name: qsTr("Page by page") }
    ]
    // The keys smooly can read, in the order they are shown when two do the same.
    readonly property var keys: App.isMac ? ["shift", "modCtrl", "modAlt", "modCmd"] : ["shift", "modCtrl", "modAlt"]
    function keyLabel(k) {
        if (App.isMac) return k === "shift" ? "⇧" : k === "modCtrl" ? "⌃" : k === "modAlt" ? "⌥" : "⌘"
        return k === "shift" ? "Shift" : k === "modCtrl" ? "Ctrl" : "Alt"
    }
    function keysFor(act) {
        const out = []
        for (const k of keys) {
            if (k === "shift") { if (act === 3 && S.shiftHoriz > 0) out.push(k) }
            else if (S[k] === act) out.push(k)
        }
        return out
    }
    function clear(act) {
        for (const k of keys) {
            if (k === "shift") { if (act === 3) S.shiftHoriz = 0 }
            else if (S[k] === act) S[k] = 0
        }
    }
    // Returns "" or why the key can't do it.
    function assign(act, k) {
        if (k === "shift" && act !== 3) return qsTr("Shift only scrolls horizontally.")
        clear(act)
        if (k === "shift") S.shiftHoriz = 1
        else S[k] = act
        return ""
    }
    // A pressed key, in this platform's terms. Qt on macOS reports Command as Control and
    // Control as Meta.
    function keyOf(qtKey) {
        if (qtKey === Qt.Key_Shift) return "shift"
        if (qtKey === Qt.Key_Alt) return "modAlt"
        if (qtKey === Qt.Key_Control) return App.isMac ? "modCmd" : "modCtrl"
        if (qtKey === Qt.Key_Meta) return App.isMac ? "modCtrl" : ""
        return ""
    }

    Repeater {
        model: root.actions
        // The label centred over a small inset key box, a small
        // grey ⓧ to its left. "Page by page" only shows while a key is set to it (older settings).
        delegate: Item {
            id: tile
            required property var modelData
            readonly property var bound: { S.modCtrl; S.modAlt; S.modCmd; S.shiftHoriz; return root.keysFor(modelData.id) }
            property bool listening: false
            property string note: ""
            readonly property int boxW: 76
            readonly property int gap: 8
            readonly property int disc: 14
            visible: modelData.id !== 4 || bound.length > 0
            // Wide enough that a long label, centred over the box, never reaches the next column.
            implicitWidth: Math.max(disc + gap + boxW, disc + gap + boxW / 2 + name.implicitWidth / 2)
            implicitHeight: name.height + 6 + field.height + (noteText.visible ? noteText.height + 4 : 0)

            Text {
                id: name
                anchors.horizontalCenter: field.horizontalCenter
                anchors.top: parent.top
                text: tile.modelData.name
                color: Theme.text
                font.pixelSize: Theme.fontSize
            }
            Rectangle {   // remove: a small grey disc with a cross
                id: clearBtn
                anchors.right: field.left
                anchors.rightMargin: tile.gap
                anchors.verticalCenter: field.verticalCenter
                width: tile.disc; height: tile.disc; radius: tile.disc / 2
                color: Theme.text2
                opacity: tile.bound.length ? (clearHover.hovered ? 0.95 : 0.7) : 0.3
                Behavior on opacity { NumberAnimation { duration: 120 } }
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Remove the key for %1").arg(tile.modelData.name)
                Accessible.onPressAction: { root.clear(tile.modelData.id); tile.note = "" }
                activeFocusOnTab: tile.bound.length > 0
                border.color: Theme.accent; border.width: activeFocus ? 2 : 0
                Keys.onSpacePressed: { root.clear(tile.modelData.id); tile.note = "" }
                Keys.onReturnPressed: { root.clear(tile.modelData.id); tile.note = "" }
                Keys.onEnterPressed: { root.clear(tile.modelData.id); tile.note = "" }
                // The cross is drawn, not typed, so it sits dead centre in any font.
                Repeater {
                    model: [45, -45]
                    Rectangle {
                        required property int modelData
                        anchors.centerIn: parent
                        width: 7; height: 1.6; radius: 0.8
                        rotation: modelData
                        color: Theme.window
                        antialiasing: true
                    }
                }
                HoverHandler { id: clearHover }
                TapHandler { enabled: tile.bound.length > 0; onTapped: { root.clear(tile.modelData.id); tile.note = "" } }
            }
            Rectangle {   // the key box: an inset well, darker than the window in dark mode
                id: field
                x: tile.disc + tile.gap
                anchors.top: name.bottom
                anchors.topMargin: 6
                width: tile.boxW; height: 26
                radius: 6
                color: tile.listening ? (Theme.dark ? "#202a36" : "#eef5ff")
                     : Theme.dark ? (fieldHover.hovered ? "#1b1b1b" : "#161616") : (fieldHover.hovered ? "#f2f2f2" : "#fafafa")
                border.color: tile.listening || field.activeFocus ? Theme.accent : Theme.line
                border.width: 1
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: tile.modelData.name + ": " + (tile.bound.length ? tile.bound.map(root.keyLabel).join(" ") : qsTr("no key"))
                Text {
                    anchors.centerIn: parent
                    text: tile.listening ? "…" : tile.bound.length ? tile.bound.map(root.keyLabel).join(" ") : ""
                    color: tile.listening ? Theme.text2 : Theme.text
                    font.pixelSize: App.isMac ? 14 : Theme.fontSize - 1
                    font.weight: Font.Medium
                }
                onActiveFocusChanged: if (!activeFocus) tile.listening = false
                Keys.onPressed: function (e) {
                    if (e.key === Qt.Key_Delete || e.key === Qt.Key_Backspace) {   // takes the key away, like the disc
                        root.clear(tile.modelData.id); tile.note = ""; tile.listening = false; e.accepted = true
                        return
                    }
                    if (!tile.listening) {
                        if (e.key === Qt.Key_Space || e.key === Qt.Key_Return || e.key === Qt.Key_Enter) { tile.listening = true; e.accepted = true }
                        return
                    }
                    e.accepted = true
                    if (e.key === Qt.Key_Escape) { tile.listening = false; return }
                    const k = root.keyOf(e.key)
                    if (k === "") { tile.note = App.isMac ? qsTr("Use ⇧, ⌃, ⌥ or ⌘") : qsTr("Use Shift, Ctrl or Alt"); return }
                    tile.note = root.assign(tile.modelData.id, k)
                    tile.listening = false
                }
                TapHandler { onTapped: { field.forceActiveFocus(); tile.listening = true; tile.note = "" } }
                HoverHandler { id: fieldHover; cursorShape: Qt.PointingHandCursor }
            }
            Caption {
                id: noteText
                anchors.horizontalCenter: field.horizontalCenter
                anchors.top: field.bottom
                anchors.topMargin: 4
                visible: tile.note !== "" || tile.listening
                text: tile.note !== "" ? tile.note : (App.isMac ? qsTr("Press ⇧ ⌃ ⌥ or ⌘") : qsTr("Press Shift, Ctrl or Alt"))
            }
        }
    }
}
