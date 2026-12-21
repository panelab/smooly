import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window
import Smooly

// The settings window: a toolbar of pages along the top, one page below it. The window
// keeps one size across pages (no jump on every tab); a longer page scrolls. Pages are
// built the first time they are opened.
ApplicationWindow {
    id: win
    title: "Smooly"
    width: 580
    height: Math.min(640, Screen.desktopAvailableHeight - 80)
    minimumWidth: 520
    minimumHeight: 380
    color: Theme.window
    visible: false

    // The Pointer page only appears where smooly has pointer settings to offer (on macOS
    // pointer speed is the system's, so the tab would hold one line of text).
    readonly property bool pointerPage: App.caps.pointerSpeed || App.caps.pointerCurve || App.caps.shake || App.caps.cursorThemes || App.platform === "Windows"
    readonly property var pages: [
        { name: qsTr("General"),   icon: "gear",    src: "pages/GeneralPage.qml" },
        { name: qsTr("Buttons"),   icon: "mouse",   src: "pages/ButtonsPage.qml" },
        { name: qsTr("Scrolling"), icon: "scroll",  src: "pages/ScrollingPage.qml" }
    ].concat(pointerPage ? [{ name: qsTr("Pointer"), icon: "pointer", src: "pages/PointerPage.qml" }] : []).concat([
        { name: qsTr("Apps"),      icon: "apps",    src: "pages/AppsPage.qml" },
        { name: qsTr("About"),     icon: "info",    src: "pages/AboutPage.qml" }
    ])
    // Opens on General when something needs attention, else on Scrolling. Set once, not
    // bound: a binding outlives C++'s setProperty (the language change puts the tab back),
    // so the engine's text being re-read after the rebuild jumped the window to Scrolling.
    property int page: -1
    property var built: [false, false, false, false, false, false]
    function show(i) { if (i < 0) return; let b = built.slice(); b[i] = true; built = b }
    // Once the first page is on screen, the rest are built in the background, a slice
    // between frames, so the first visit to any tab shows a finished page at once.
    property bool preload: false
    Timer { interval: 250; running: win.visible && !win.preload; onTriggered: win.preload = true }
    onPageChanged: show(page)
    Component.onCompleted: if (page < 0) page = App.engineError !== "" || (App.engineProblem.text || "") !== "" ? 0 : 2

    // Buttons are captured only while the pointer is over the "+" field on the Buttons page.
    onActiveChanged: {
        if (!active) App.capturing = false
        // Back from System Settings (or anywhere) with the engine still stopped: try again,
        // so allowing access takes effect without a click or a relaunch.
        else if (App.engineError !== "") App.retryEngine()
    }

    header: Rectangle {
        id: toolbar
        height: 66 + App.titleBarInset
        color: Theme.toolbar
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.line }
        // macOS draws the toolbar under the title bar (App.titleBarInset > 0): its empty
        // area then moves the window, as a title bar would. The move starts on the press:
        // macOS hands the drag to the window server only while the event being handled is
        // that mouse event, and a DragHandler that waited for the drag threshold often
        // asked later than that, so the window sometimes didn't move. The tabs sit above
        // this and keep their clicks.
        MouseArea {
            anchors.fill: parent
            enabled: App.titleBarInset > 0
            acceptedButtons: Qt.LeftButton
            onPressed: win.startSystemMove()
            onDoubleClicked: win.visibility === Window.Maximized ? win.showNormal() : win.showMaximized()
        }
        Row {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: App.titleBarInset / 2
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
                    Accessible.onPressAction: win.page = index
                    border.color: Theme.accent; border.width: activeFocus ? 2 : 0
                    Keys.onSpacePressed: win.page = index
                    Keys.onReturnPressed: win.page = index
                    Keys.onEnterPressed: win.page = index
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
                    TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: win.page = tab.index }   // keeps the press: no window move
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
                active: win.built[index] || win.preload
                asynchronous: !win.built[index]
                source: win.pages[index].src
            }
        }
    }

    ChoiceMenu { id: choiceMenu }
    // Screenshot harness only (SMOOLY_SHOT_DIR): the menu as it opens over a pop-up button.
    Item { id: shotAnchor; x: 154; y: 150; width: 120; height: Theme.controlHeight }
    function shotMenu() { choiceMenu.openFor(shotAnchor, App.choices("smoothness"), 3, null) }
    function shotMenuClose() { choiceMenu.close() }
    TextPrompt { id: prompt }
    Confirm { id: confirm }
    Toast { id: toast }
    Connections {
        target: App.buttons
        function onMessage(t) { toast.show(t) }
    }
    // What smooly has to say while its window is in front (a cursor pack it couldn't add,
    // access it couldn't get) shows here; the tray only speaks when the window is not.
    Connections {
        target: App
        function onNotify(t) { if (win.active) toast.show(t) }
    }
}
