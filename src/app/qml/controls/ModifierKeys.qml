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
    columnSpacing: 36
    rowSpacing: 18

    // kModActions ids: 1 Turbo · 2 Precise · 3 Scroll sideways · 4 Page by page · 5 Smooth zoom
    readonly property var actions: [
        { id: 3, name: "Scroll horizontally" }, { id: 5, name: "Zoom in or out" },
        { id: 1, name: "Scroll swiftly" },      { id: 2, name: "Scroll precisely" },
        { id: 4, name: "Page by page" }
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
        if (k === "shift" && act !== 3) return "Shift only scrolls horizontally."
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
        // Label centred over its key box, the remove button to the box's left (Mac Mouse Fix's
        // layout). "Page by page" only shows while a key is set to it (older settings).
        delegate: Item {
            id: tile
            required property var modelData
            readonly property var bound: { S.modCtrl; S.modAlt; S.modCmd; S.shiftHoriz; return root.keysFor(modelData.id) }
            property bool listening: false
            property string note: ""
            visible: modelData.id !== 4 || bound.length > 0
            implicitWidth: 34 + field.width
            implicitHeight: name.height + 8 + field.height + (tile.note !== "" ? noteText.height + 4 : 0)

            Text {
                id: name
                anchors.horizontalCenter: field.horizontalCenter
                anchors.top: parent.top
                text: tile.modelData.name
                color: Theme.text
                font.pixelSize: Theme.fontSize
            }
            Rectangle {   // remove: a grey disc with a cross
                id: clearBtn
                anchors.right: field.left
                anchors.rightMargin: 12
                anchors.verticalCenter: field.verticalCenter
                width: 20; height: 20; radius: 10
                color: Theme.text2
                opacity: tile.bound.length ? (clearHover.hovered ? 1.0 : 0.75) : 0.3
                Accessible.role: Accessible.Button
                Accessible.name: "Remove the key for " + tile.modelData.name
                Accessible.onPressAction: { root.clear(tile.modelData.id); tile.note = "" }
                Text {
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: -1
                    text: "×"
                    color: Theme.window
                    font.pixelSize: 16; font.bold: true
                }
                HoverHandler { id: clearHover }
                TapHandler { enabled: tile.bound.length > 0; onTapped: { root.clear(tile.modelData.id); tile.note = "" } }
            }
            Rectangle {
                id: field
                anchors.right: parent.right
                anchors.top: name.bottom
                anchors.topMargin: 8
                width: 148; height: 44
                radius: 8
                color: Theme.control
                border.color: tile.listening ? Theme.accent : fieldHover.hovered ? Theme.controlLine : Theme.line
                border.width: tile.listening ? 2 : 1
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: tile.modelData.name + ": " + (tile.bound.length ? tile.bound.map(root.keyLabel).join(" ") : "no key")
                Text {
                    anchors.centerIn: parent
                    text: tile.listening ? "Press a key…" : tile.bound.length ? tile.bound.map(root.keyLabel).join("  ") : ""
                    color: tile.listening ? Theme.text2 : Theme.text
                    font.pixelSize: tile.listening ? Theme.fontSize : (App.isMac ? 20 : Theme.fontSize + 2)
                }
                onActiveFocusChanged: if (!activeFocus) tile.listening = false
                Keys.onPressed: function (e) {
                    if (!tile.listening) {
                        if (e.key === Qt.Key_Space || e.key === Qt.Key_Return) { tile.listening = true; e.accepted = true }
                        return
                    }
                    e.accepted = true
                    if (e.key === Qt.Key_Escape) { tile.listening = false; return }
                    const k = root.keyOf(e.key)
                    if (k === "") { tile.note = App.isMac ? "Use ⇧, ⌃, ⌥ or ⌘." : "Use Shift, Ctrl or Alt."; return }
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
                visible: tile.note !== ""
                text: tile.note
            }
        }
    }
}
