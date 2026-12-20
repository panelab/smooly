import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtQuick.Layouts
import Smooly

// Timing and behaviour shared by every button. Built only while open.
Popup {
    id: root
    modal: true
    focus: true
    parent: T.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent.width - 40, 460)
    height: Math.min(parent.height - 40, col.implicitHeight + 36)
    padding: 18
    T.Overlay.modal: Rectangle { color: Theme.dark ? "#80000000" : "#40000000" }
    background: Rectangle { color: Theme.card; radius: 10; border.color: Theme.line }

    contentItem: Flickable {
        contentHeight: col.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ColumnLayout {
            id: col
            width: parent.width
            spacing: 12
            Label2 { text: qsTr("Button options"); font.weight: Font.DemiBold; font.pixelSize: Theme.title }
            Choice { key: "holdDelay"; text: qsTr("Hold after:"); caption: qsTr("How long a press lasts before it counts as Hold.") }
            Choice { key: "dblSpeed"; text: qsTr("Double-click speed:") }
            Choice { key: "dragZone"; text: qsTr("Drag starts after:"); caption: qsTr("How far a held button moves before it counts as a drag.") }
            Choice { key: "debounce"; text: qsTr("Ignore double presses:"); caption: qsTr("For worn switches that click twice.") }
            Divider {}
            Check { key: "invertDrag"; text: qsTr("Invert Click and Drag") }
            Check {
                key: "lockPointer"
                text: qsTr("Keep the pointer still during Click and Drag")
                caption: qsTr("For gestures, desktops, zoom and volume drags. Recommended for trackballs. Scroll drags always keep it still.")
            }
            Check {
                visible: App.isMac
                key: "trackpadSwipe"
                text: qsTr("Trackpad-style Spaces and Mission Control")
                caption: qsTr("Switch Space and Mission Control drags slide and open with the hand, like a trackpad swipe. Off: they press the keyboard shortcuts.")
            }
            Check { key: "reverseCS"; text: qsTr("Reverse Click and Scroll") }
            Choice { key: "autoSpeed"; text: qsTr("Autoscroll speed:") }
            Choice { key: "deskDist"; text: qsTr("Swipe distance:"); caption: qsTr("For Switch desktop and Navigate drags.") }
            Choice { key: "autoClickHz"; text: qsTr("Auto-click speed:") }
            Divider {}
            Check { key: "trail"; text: qsTr("Draw the gesture trail"); visible: App.platform === "Windows" }
            Check { key: "holdPulse"; text: qsTr("Flash a ring when Hold fires"); visible: App.platform === "Windows" }
            Check {
                visible: App.caps.logitech
                key: "logi"
                text: qsTr("Logitech thumb and wheel-mode buttons")
                caption: qsTr("Talks HID++ to Logitech mice so those buttons can be added here. smooly steps aside while Options+ or G HUB is running.")
            }
            Btn { Layout.alignment: Qt.AlignRight; text: qsTr("Done"); primary: true; onClicked: root.close() }
        }
    }
}
