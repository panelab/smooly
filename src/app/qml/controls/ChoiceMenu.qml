import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import Smooly

// The one pop-up list every PopButton in the window shares. It opens over its button with
// the current item under the pointer, like a native pop-up menu: no opening animation (it
// is opened many times), a short fade as it closes. One highlight follows both the pointer
// and the keyboard; typing letters jumps to the matching item.
//
// A plain item on the window overlay rather than a Popup: opening a Popup cancels the
// mouse press that opened it, which breaks the native press-drag-release gesture.
FocusScope {
    id: root
    parent: T.Overlay.overlay
    visible: false
    z: 1000
    readonly property bool opened: visible && !fade.running
    signal closed()
    property var items: []
    property int current: -1
    property var onPick: null
    property Item anchorItem: null
    readonly property int rowH: App.isMac ? 22 : 26
    readonly property int padding: 5
    property Item returnFocus: null
    onClosed: anchorItem = null

    function open() { fade.stop(); opacity = 1; visible = true }
    function close() { if (visible && !fade.running) fade.start() }
    NumberAnimation {
        id: fade
        target: root; property: "opacity"; from: 1; to: 0; duration: 120; easing.type: Easing.OutCubic
        onFinished: {
            // Focus goes back to the button only if the menu still had it: a pick that opened
            // something (Rename's text field) has moved focus there, and taking it back left
            // the typing going nowhere.
            const f = root.Window.activeFocusItem
            let mine = !f
            for (let p = f; p && !mine; p = p.parent) if (p === root) mine = true
            root.visible = false; root.opacity = 1
            if (root.returnFocus && mine) root.returnFocus.forceActiveFocus()
            root.closed()
        }
    }
    Keys.onEscapePressed: close()
    // Like a native menu, it goes away when another app or window takes focus.
    Connections {
        target: root.Window.window
        enabled: root.visible
        function onActiveChanged() { if (!root.Window.window.active) root.close() }
    }
    // A press anywhere else closes the menu and does nothing more, as a native menu does.
    MouseArea {
        parent: root.parent
        anchors.fill: parent
        z: 999
        enabled: root.visible
        visible: root.visible
        acceptedButtons: Qt.AllButtons
        onPressed: root.close()
        onWheel: (w) => { w.accepted = true }
    }

    // Widest item, measured once per open (a handful of strings), not per delegate.
    TextMetrics { id: tm; font.pixelSize: Theme.fontSize }
    function widest(list) {
        let w = 0
        for (let i = 0; i < list.length; i++) { tm.text = list[i]; if (tm.advanceWidth > w) w = tm.advanceWidth }
        return Math.ceil(w)
    }

    function openFor(anchor, items, current, cb) {
        root.items = items
        root.current = current
        root.onPick = cb
        root.anchorItem = anchor
        root.returnFocus = anchor
        // Empty entries are choices this platform doesn't offer: they take no room.
        let shown = 0, above = 0
        for (let k = 0; k < items.length; k++) if (items[k] !== "") { if (k < current) above++; shown++ }
        const want = Math.min(shown * rowH + 2 * padding, parent.height - 16)
        const p = anchor.mapToItem(parent, 0, 0)
        width = Math.max(App.isMac ? anchor.width + 8 : anchor.width, Math.min(widest(items) + 48, 380))
        height = want
        let y0
        if (App.isMac) {
            // The current item lands on top of the button's own text, as a macOS pop-up does.
            y0 = p.y + (anchor.height - rowH) / 2 - above * rowH - padding
        } else {
            // Windows and Linux drop the list below the box, or above it when there's no room.
            y0 = p.y + anchor.height + 2
            if (y0 + want > parent.height - 8 && p.y - want - 2 >= 8) y0 = p.y - want - 2
        }
        y0 = Math.max(8, Math.min(y0, parent.height - want - 8))
        x = Math.max(8, Math.min(App.isMac ? p.x - 4 : p.x, parent.width - width - 8))
        y = y0
        list.currentIndex = nextShown(Math.max(0, current) - 1, 1)
        typed = ""
        open()
        // Once laid out (the list was hidden until now), bring the current item into view.
        list.forceLayout()
        list.positionViewAtIndex(list.currentIndex, ListView.Center)
        list.forceActiveFocus()
    }

    // The next entry that is shown, from i (exclusive) in direction d; i itself if none.
    function nextShown(i, d) {
        for (let k = i + d; k >= 0 && k < items.length; k += d) if (items[k] !== "") return k
        return Math.max(0, Math.min(i, items.length - 1))
    }

    // Press-drag-release from the pop-up button, as on macOS and Windows: the row under
    // the pointer lights up while the button is still held, and releasing on it picks it.
    function rowAt(from, px, py) {
        const p = from.mapToItem(list, px, py)
        if (p.x < 0 || p.y < 0 || p.x > list.width || p.y > list.height) return -1
        return list.indexAt(p.x + list.contentX, p.y + list.contentY)
    }
    function dragOver(from, px, py) { const i = rowAt(from, px, py); if (i >= 0) list.currentIndex = i }
    function releaseOn(from, px, py) {
        const i = rowAt(from, px, py)
        if (i >= 0) list.pick(i)
        else close()                       // let go outside the menu after a drag: nothing changes
    }

    // Type-ahead: letters typed within a second build a prefix to jump to.
    property string typed: ""
    Timer { id: typeReset; interval: 1000; onTriggered: root.typed = "" }
    function typeAhead(t) {
        typed += t.toLowerCase()
        typeReset.restart()
        for (let k = 0; k < items.length; k++) {
            if (String(items[k]).toLowerCase().startsWith(typed)) { list.currentIndex = k; list.positionViewAtIndex(k, ListView.Contain); return }
        }
    }

    Item {
        anchors.fill: parent
        // A soft two-step shadow drawn with plain rectangles: elevation without an effect pass.
        Rectangle { anchors.fill: parent; anchors.leftMargin: -2; anchors.rightMargin: -2; anchors.bottomMargin: -5; anchors.topMargin: 1; radius: 13; color: Theme.shadow; opacity: Theme.dark ? 0.30 : 0.06 }
        Rectangle { anchors.fill: parent; anchors.leftMargin: -1; anchors.rightMargin: -1; anchors.bottomMargin: -2; radius: 11; color: Theme.shadow; opacity: Theme.dark ? 0.35 : 0.08 }
        Rectangle { anchors.fill: parent; radius: 10; color: Theme.menu; border.color: Theme.menuLine; border.width: 1 }
    }

    ListView {
        id: list
        anchors.fill: parent
        anchors.margins: root.padding
        clip: true
        model: root.items
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationEnabled: false
        Keys.onUpPressed: { currentIndex = root.nextShown(currentIndex, -1); positionViewAtIndex(currentIndex, ListView.Contain) }
        Keys.onDownPressed: { currentIndex = root.nextShown(currentIndex, 1); positionViewAtIndex(currentIndex, ListView.Contain) }
        highlightMoveDuration: 0
        reuseItems: true
        Keys.onReturnPressed: pick(currentIndex)
        Keys.onEnterPressed: pick(currentIndex)
        Keys.onSpacePressed: pick(currentIndex)
        Keys.onPressed: (e) => { if (e.text.length === 1 && e.text > " ") { root.typeAhead(e.text); e.accepted = true } }
        function pick(i) {
            if (!root.opened) return
            const cb = root.onPick
            root.close()
            if (cb && i >= 0) cb(i)
        }
        delegate: Rectangle {
            id: row
            required property int index
            required property var modelData
            readonly property bool lit: ListView.isCurrentItem
            width: ListView.view.width
            visible: row.modelData !== ""
            height: visible ? root.rowH : 0
            radius: App.isMac ? 5 : 4
            color: lit ? (App.isMac ? Theme.accent : Theme.menuHi) : "transparent"
            Text {
                x: 9; anchors.verticalCenter: parent.verticalCenter
                visible: row.index === root.current
                text: "✓"
                color: row.lit && App.isMac ? Theme.accentText : Theme.text
                font.pixelSize: Theme.small
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                x: 26
                width: parent.width - 34
                elide: Text.ElideRight
                text: row.modelData
                color: row.lit && App.isMac ? Theme.accentText : Theme.text
                font.pixelSize: Theme.fontSize
            }
            HoverHandler { onHoveredChanged: if (hovered) list.currentIndex = row.index }
            TapHandler { onTapped: list.pick(row.index) }
        }
        ScrollBar.vertical: ScrollBar { policy: list.contentHeight > list.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
    }
}
