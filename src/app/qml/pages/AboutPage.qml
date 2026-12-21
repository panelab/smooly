import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    spacing: 10
    Image {
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: 4
        width: 64; height: 64
        Layout.preferredWidth: 64; Layout.preferredHeight: 64
        sourceSize: Qt.size(64 * Screen.devicePixelRatio, 64 * Screen.devicePixelRatio)
        source: "qrc:/qt/qml/Smooly/icons/smooly.svg"
    }
    Label2 { Layout.alignment: Qt.AlignHCenter; text: "smooly"; font.pixelSize: 20; font.weight: Font.DemiBold }
    Caption { Layout.alignment: Qt.AlignHCenter; text: qsTr("Version %1 for %2").arg(App.version).arg(App.platform) }
    Caption { Layout.alignment: Qt.AlignHCenter; text: qsTr("Made by Nischal Dahal (broisnees). Free and open source.") }
    Caption {   // why this copy doesn't update itself (a package manager owns it)
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        visible: !App.caps.autoUpdate && (App.caps.updateNote || "") !== ""
        text: App.caps.updateNote || ""
    }
    Divider { Layout.topMargin: 8 }

    GridLayout {
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: 6
        columns: 2
        columnSpacing: 60
        rowSpacing: 14
        LinkItem { icon: "bug"; text: qsTr("Report a problem"); onClicked: App.openUrl("https://github.com/panelab/smooly/issues/new") }
        LinkItem { icon: "github"; text: qsTr("Source on GitHub"); onClicked: App.openUrl("https://github.com/panelab/smooly") }
        LinkItem { icon: "globe"; text: qsTr("Website"); onClicked: App.openUrl("https://nischal-dahal.com.np") }
        LinkItem { icon: "mail"; text: qsTr("Send an email"); onClicked: App.openUrl("mailto:nischaldahal01395@gmail.com") }
        LinkItem { icon: "refresh"; text: qsTr("Check for updates"); visible: App.caps.autoUpdate; onClicked: App.checkForUpdates() }
        LinkItem { icon: "refresh"; text: qsTr("Releases"); visible: !App.caps.autoUpdate; onClicked: App.openUrl("https://github.com/panelab/smooly/releases") }
        LinkItem { icon: "heart"; text: qsTr("Support smooly"); onClicked: App.openUrl("https://nischal-dahal.com.np/donate") }
    }
    Divider { Layout.topMargin: 8 }
    Caption {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        // The bundled cursors (GPL-3.0) and fonts (OFL) require their licence notices to be reachable.
        textFormat: Text.StyledText
        linkColor: Theme.accent
        readonly property string url: "https://github.com/panelab/smooly/blob/master/cursors/ATTRIBUTION.txt"
        text: "<a href=\"" + url + "\">" + qsTr("Open-source licences") + "</a>"
        onLinkActivated: (link) => App.openUrl(link)
        HoverHandler { cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor }
        activeFocusOnTab: true
        Accessible.role: Accessible.Link
        Accessible.name: qsTr("Open-source licences")
        Accessible.onPressAction: App.openUrl(url)
        Keys.onSpacePressed: App.openUrl(url)
        Keys.onReturnPressed: App.openUrl(url)
        Keys.onEnterPressed: App.openUrl(url)
        Rectangle {   // focus ring around the link
            anchors.centerIn: parent
            width: parent.contentWidth + 8; height: parent.contentHeight + 4
            radius: 4
            color: "transparent"
            border.color: Theme.accent; border.width: 2
            visible: parent.activeFocus
        }
    }
}
