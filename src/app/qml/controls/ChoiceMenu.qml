import QtQuick
import QtQuick.Controls
import Smooly

// The one pop-up list every PopButton in the window shares. It opens over its button with
// the current item under the pointer, like a native pop-up menu: no opening animation (it
// is opened many times), a short fade as it closes. One highlight follows both the pointer
// and the keyboard; typing letters jumps to the matching item.
Popup {
    id: root
    property var items: []
    property int current: -1
    property var onPick: null
    property Item anchorItem: null
    readonly property int rowH: App.isMac ? 22 : 26
    padding: 5
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onClosed: anchorItem = null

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
        const want = Math.min(items.length * rowH + 2 * padding, parent.height - 16)
        const p = anchor.mapToItem(parent, 0, 0)
        width = Math.max(anchor.width + 8, Math.min(widest(items) + 48, 380))
        height = want
        // The current item lands on top of the button's own text, as a native pop-up does.
        let y0 = p.y + (anchor.height - rowH) / 2 - Math.max(0, current) * rowH - padding
        y0 = Math.max(8, Math.min(y0, parent.height - want - 8))
        x = Math.max(8, Math.min(p.x - 4, parent.width - width - 8))
        y = y0
        list.currentIndex = Math.max(0, current)
        typed = ""
        open()
        list.positionViewAtIndex(Math.max(0, current), ListView.Contain)
        list.forceActiveFocus()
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

    enter: null
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 120; easing.type: Easing.OutCubic } }

    background: Item {
        // A soft two-step shadow drawn with plain rectangles: elevation without an effect pass.
        Rectangle { anchors.fill: parent; anchors.leftMargin: -2; anchors.rightMargin: -2; anchors.bottomMargin: -5; anchors.topMargin: 1; radius: 13; color: Theme.shadow; opacity: Theme.dark ? 0.30 : 0.06 }
        Rectangle { anchors.fill: parent; anchors.leftMargin: -1; anchors.rightMargin: -1; anchors.bottomMargin: -2; radius: 11; color: Theme.shadow; opacity: Theme.dark ? 0.35 : 0.08 }
        Rectangle { anchors.fill: parent; radius: 10; color: Theme.menu; border.color: Theme.menuLine; border.width: 1 }
    }

    contentItem: ListView {
        id: list
        clip: true
        model: root.items
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationEnabled: true
        highlightMoveDuration: 0
        reuseItems: true
        Keys.onReturnPressed: pick(currentIndex)
        Keys.onEnterPressed: pick(currentIndex)
        Keys.onSpacePressed: pick(currentIndex)
        Keys.onPressed: (e) => { if (e.text.length === 1 && e.text > " ") { root.typeAhead(e.text); e.accepted = true } }
        function pick(i) {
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
            height: root.rowH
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
