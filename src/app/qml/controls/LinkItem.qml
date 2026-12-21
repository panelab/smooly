import QtQuick
import QtQuick.Layouts
import Smooly

// An About-page link: icon + accent text.
RowLayout {
    id: root
    property string icon
    property alias text: t.text
    signal clicked()
    spacing: 8
    activeFocusOnTab: true
    Accessible.role: Accessible.Link
    Accessible.name: t.text
    Accessible.onPressAction: root.clicked()
    Keys.onSpacePressed: root.clicked()
    Keys.onReturnPressed: root.clicked()
    Keys.onEnterPressed: root.clicked()
    Image {
        width: 18; height: 18
        Layout.preferredWidth: 18; Layout.preferredHeight: 18
        sourceSize: Qt.size(18 * Screen.devicePixelRatio, 18 * Screen.devicePixelRatio)
        source: Theme.icon(root.icon, Theme.accent)
    }
    Text {
        id: t
        color: Theme.accent
        font.pixelSize: Theme.fontSize
        font.underline: hover.hovered || root.activeFocus
        HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: root.clicked() }
    }
}
