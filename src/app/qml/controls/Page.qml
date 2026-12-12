import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Smooly

// A settings page: a column of rows with the standard margins, scrolling when the window
// can't fit it. Scrolling is the desktop's, not a touch flick: the wheel and trackpad move
// the content by exactly what the system sends (pixel deltas from trackpads and smooth
// scrollers, three lines a notch otherwise), with no Qt-side momentum on top, and the
// content can't be dragged with the mouse. The scroll bar stays visible while there is
// more to see outside macOS, where overlay scroll bars are the norm.
Flickable {
    id: root
    default property alias content: col.data
    property alias spacing: col.spacing
    implicitHeight: col.implicitHeight + 2 * Theme.pad
    contentHeight: col.implicitHeight + 2 * Theme.pad
    contentWidth: width
    clip: true
    interactive: false
    boundsBehavior: Flickable.StopAtBounds
    readonly property bool overflows: contentHeight > height + 1
    ScrollBar.vertical: ScrollBar {
        policy: !root.overflows ? ScrollBar.AlwaysOff : App.isMac ? ScrollBar.AsNeeded : ScrollBar.AlwaysOn
    }
    function scrollBy(dy) {
        const max = Math.max(0, contentHeight - height)
        contentY = Math.max(0, Math.min(max, contentY + dy))
    }
    WheelHandler {
        enabled: root.overflows
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        orientation: Qt.Vertical
        onWheel: (e) => {
            const dy = e.pixelDelta.y !== 0 ? -e.pixelDelta.y : -e.angleDelta.y / 120 * 3 * 16
            root.scrollBy(dy)
        }
    }
    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_PageDown) { scrollBy(height * 0.9); e.accepted = true }
        else if (e.key === Qt.Key_PageUp) { scrollBy(-height * 0.9); e.accepted = true }
    }
    // Tabbing to a control that is scrolled out of view brings it into view.
    Connections {
        target: root.Window.window
        function onActiveFocusItemChanged() {
            const it = root.Window.window ? root.Window.window.activeFocusItem : null
            if (!it || !root.visible || !root.overflows) return
            let p = it.parent
            while (p && p !== col) p = p.parent
            if (!p) return
            const r = it.mapToItem(root.contentItem, 0, 0)
            if (r.y < root.contentY + 8) root.scrollBy(r.y - root.contentY - 8)
            else if (r.y + it.height > root.contentY + root.height - 8) root.scrollBy(r.y + it.height - (root.contentY + root.height) + 8)
        }
    }
    ColumnLayout {
        id: col
        x: Theme.pad + 18
        y: Theme.pad
        width: root.width - 2 * (Theme.pad + 18)
        spacing: Theme.rowGap
    }
}
