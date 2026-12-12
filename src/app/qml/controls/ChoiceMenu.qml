import QtQuick
import QtQuick.Controls
import Smooly

// The one pop-up list every PopButton in the window shares. It opens over its button with
// the current item under the pointer, like a native pop-up button.
Popup {
    id: root
    property var items: []
    property int current: -1
    property var onPick: null
    padding: 4
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    function openFor(anchor, items, current, cb) {
        root.items = items
        root.current = current
        root.onPick = cb
        const rowH = 24
        const want = Math.min(items.length * rowH + 8, parent.height - 16)
        const p = anchor.mapToItem(parent, 0, 0)
        width = Math.max(anchor.width, list.contentWidthHint + 40)
        height = want
        let y0 = p.y - Math.max(0, current) * rowH - 4
        y0 = Math.max(8, Math.min(y0, parent.height - want - 8))
        x = Math.max(8, Math.min(p.x, parent.width - width - 8))
        y = y0
        list.currentIndex = current
        open()
        list.positionViewAtIndex(Math.max(0, current), ListView.Contain)
        list.forceActiveFocus()
    }

    background: Rectangle {
        color: Theme.cardAlt
        radius: 8
        border.color: Theme.line
    }

    contentItem: ListView {
        id: list
        property real contentWidthHint: 160
        clip: true
        model: root.items
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationEnabled: true
        highlightMoveDuration: 0
        Keys.onReturnPressed: pick(currentIndex)
        Keys.onSpacePressed: pick(currentIndex)
        function pick(i) {
            const cb = root.onPick
            root.close()
            if (cb && i >= 0) cb(i)
        }
        delegate: Rectangle {
            required property int index
            required property var modelData
            width: ListView.view.width
            height: 24
            radius: 5
            color: (hover.hovered || ListView.isCurrentItem && list.activeFocus && !hoverAny.hovered) ? Theme.accent : "transparent"
            Text {
                anchors.verticalCenter: parent.verticalCenter
                x: 22
                width: parent.width - 30
                elide: Text.ElideRight
                text: modelData
                color: parent.color === Theme.accent ? Theme.accentText : Theme.text
                font.pixelSize: Theme.fontSize
                Component.onCompleted: if (implicitWidth + 40 > list.contentWidthHint) list.contentWidthHint = Math.min(implicitWidth + 40, 360)
            }
            Text {
                x: 7; anchors.verticalCenter: parent.verticalCenter
                visible: index === root.current
                text: "✓"
                color: parent.color === Theme.accent ? Theme.accentText : Theme.text
                font.pixelSize: 12
            }
            HoverHandler { id: hover }
            TapHandler { onTapped: list.pick(index) }
        }
        HoverHandler { id: hoverAny }
        ScrollBar.vertical: ScrollBar { policy: list.contentHeight > list.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
    }
}
