import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import Smooly

// The settings window: a toolbar of pages along the top, one page below it. The window
// takes the height of the page it shows (up to most of the screen; beyond that the page
// scrolls). Pages are built the first time they are opened.
ApplicationWindow {
    id: win
    title: "smooly"
    width: 580
    minimumWidth: 520
    minimumHeight: 360
    color: Theme.window
    visible: false

    readonly property var pages: [
        { name: "General",   icon: "gear",    src: "pages/GeneralPage.qml" },
        { name: "Buttons",   icon: "mouse",   src: "pages/ButtonsPage.qml" },
        { name: "Scrolling", icon: "scroll",  src: "pages/ScrollingPage.qml" },
        { name: "Pointer",   icon: "pointer", src: "pages/PointerPage.qml" },
        { name: "Apps",      icon: "apps",    src: "pages/AppsPage.qml" },
        { name: "About",     icon: "info",    src: "pages/AboutPage.qml" }
    ]
    property int page: App.engineError !== "" ? 0 : 2
    property var built: [false, false, false, false, false, false]

    function fitHeight() {
        const ld = stack.children[win.page]
        if (!ld || !ld.item) return
        const want = toolbar.height + ld.item.implicitHeight
        const cap = Screen.desktopAvailableHeight * 0.85
        win.height = Math.max(win.minimumHeight, Math.min(want, cap))
    }
    function growHeight() {
        const ld = stack.children[win.page]
        if (!ld || !ld.item) return
        const want = Math.min(toolbar.height + ld.item.implicitHeight, Screen.desktopAvailableHeight * 0.85)
        if (want > win.height) win.height = want
    }
    onPageChanged: { let b = built.slice(); b[page] = true; built = b; Qt.callLater(fitHeight) }
    Component.onCompleted: { let b = built.slice(); b[page] = true; built = b; Qt.callLater(fitHeight) }

    // Buttons are captured only while the pointer is over the "+" field on the Buttons page.
    onActiveChanged: if (!active) App.capturing = false

    header: Rectangle {
        id: toolbar
        height: 66
        color: Theme.toolbar
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.line }
        Row {
            anchors.centerIn: parent
            spacing: 4
            Repeater {
                model: win.pages.length
                delegate: Rectangle {
                    id: tab
                    required property int index
                    readonly property bool current: win.page === index
                    width: Math.max(64, lbl.implicitWidth + 18)
                    height: 54
                    radius: 8
                    color: current ? Theme.selected : (hover.hovered ? Qt.rgba(0.5, 0.5, 0.5, 0.12) : "transparent")
                    activeFocusOnTab: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: win.pages[index].name
                    Keys.onSpacePressed: win.page = index
                    Image {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 7
                        width: 22; height: 22
                        sourceSize: Qt.size(22 * Screen.devicePixelRatio, 22 * Screen.devicePixelRatio)
                        source: Theme.icon(win.pages[tab.index].icon, tab.current ? Theme.accent : Theme.text2)
                    }
                    Text {
                        id: lbl
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 33
                        text: win.pages[tab.index].name
                        color: tab.current ? Theme.accent : Theme.text2
                        font.pixelSize: Theme.small
                    }
                    HoverHandler { id: hover }
                    TapHandler { onTapped: win.page = tab.index }
                }
            }
        }
    }

    Shortcut { sequences: [StandardKey.Close]; onActivated: win.close() }
    Shortcut { sequence: "Ctrl+Tab"; onActivated: win.page = (win.page + 1) % win.pages.length }
    Shortcut { sequence: "Ctrl+Shift+Tab"; onActivated: win.page = (win.page + win.pages.length - 1) % win.pages.length }

    StackLayout {
        id: stack
        anchors.fill: parent
        currentIndex: win.page
        Repeater {
            model: win.pages.length
            delegate: Loader {
                required property int index
                active: win.built[index]
                source: win.pages[index].src
                onLoaded: if (index === win.page) Qt.callLater(win.fitHeight)
                // A page that grows (a button added) grows the window; it never shrinks under the pointer.
                Connections {
                    target: item
                    ignoreUnknownSignals: true
                    function onImplicitHeightChanged() { if (index === win.page) Qt.callLater(win.growHeight) }
                }
            }
        }
    }

    ChoiceMenu { id: choiceMenu }
    TextPrompt { id: prompt }
    Confirm { id: confirm }
    Toast { id: toast }
    Connections {
        target: App.buttons
        function onMessage(t) { toast.show(t) }
    }
}
