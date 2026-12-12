import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Smooly

// A settings page: a column of rows with the standard margins, scrolling when the window
// can't fit it. implicitHeight is the full content height (the window sizes itself to it).
Flickable {
    id: root
    default property alias content: col.data
    property alias spacing: col.spacing
    implicitHeight: col.implicitHeight + 2 * Theme.pad
    contentHeight: col.implicitHeight + 2 * Theme.pad
    contentWidth: width
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    interactive: contentHeight > height
    ScrollBar.vertical: ScrollBar { policy: root.interactive ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
    ColumnLayout {
        id: col
        x: Theme.pad + 18
        y: Theme.pad
        width: root.width - 2 * (Theme.pad + 18)
        spacing: Theme.rowGap
    }
}
