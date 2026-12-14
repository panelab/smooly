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
            Label2 { text: "Button options"; font.weight: Font.DemiBold; font.pixelSize: Theme.title }
            Choice { key: "holdDelay"; text: "Hold after:"; caption: "How long a press lasts before it counts as Hold." }
            Choice { key: "dblSpeed"; text: "Double-click speed:" }
            Choice { key: "dragZone"; text: "Drag starts after:"; caption: "How far a held button moves before it counts as a drag." }
            Choice { key: "debounce"; text: "Ignore double presses:"; caption: "For worn switches that click twice." }
            Divider {}
            Check { key: "invertDrag"; text: "Invert Click and Drag" }
            Check {
                key: "lockPointer"
                text: "Keep the pointer still during Click and Drag"
                caption: "For gestures, desktops, zoom and volume drags. Recommended for trackballs. Scroll drags always keep it still."
            }
            Check {
                visible: App.isMac
                key: "trackpadSwipe"
                text: "Trackpad-style Spaces and Mission Control"
                caption: "Switch Space and Mission Control drags slide and open with the hand, like a trackpad swipe. Off: they press the keyboard shortcuts."
            }
            Check { key: "reverseCS"; text: "Reverse Click and Scroll" }
            Choice { key: "autoSpeed"; text: "Autoscroll speed:" }
            Choice { key: "deskDist"; text: "Swipe distance:"; caption: "For Switch desktop and Navigate drags." }
            Choice { key: "autoClickHz"; text: "Auto-click speed:" }
            Divider {}
            Check { key: "trail"; text: "Draw the gesture trail"; visible: App.platform === "Windows" }
            Check { key: "holdPulse"; text: "Flash a ring when Hold fires"; visible: App.platform === "Windows" }
            Check {
                visible: App.caps.logitech
                key: "logi"
                text: "Logitech thumb and wheel-mode buttons"
                caption: "Talks HID++ to Logitech mice so those buttons can be added here. smooly steps aside while Options+ or G HUB is running."
            }
            Btn { Layout.alignment: Qt.AlignRight; text: "Done"; primary: true; onClicked: root.close() }
        }
    }
}
