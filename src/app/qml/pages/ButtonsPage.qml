import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    id: page

    Check {
        key: "buttonsOn"
        text: qsTr("Button actions")
        caption: qsTr("Off: every mouse button does what it does without smooly. Your buttons below stay saved.")
    }

    // ---- the "+" field: buttons are captured only while the pointer is inside it
    Rectangle {
        id: capture
        Layout.fillWidth: true
        implicitHeight: 128
        radius: 8
        color: Theme.card
        border.color: App.capturing ? Theme.accent : Theme.line
        border.width: App.capturing ? 2 : 1
        Accessible.name: qsTr("Add a mouse button: move the pointer here and press the button")
        Image {
            anchors.centerIn: parent
            width: 46; height: 46
            sourceSize: Qt.size(46 * Screen.devicePixelRatio, 46 * Screen.devicePixelRatio)
            source: Theme.icon("plus", App.capturing ? Theme.accent : Theme.text2)
        }
        // Tell the engine exactly where the field is on screen, then start capturing. The
        // place is sent again as the pointer moves over the field, so a page scrolled (or a
        // window moved) under a resting hover never leaves a stale rectangle behind.
        function sendRect() {
            const p = capture.mapToGlobal(0, 0)
            App.setCaptureRect(p.x, p.y, capture.width, capture.height)
        }
        HoverHandler {
            id: capHover
            property real since: 0     // when the pointer came in
            onHoveredChanged: {
                if (hovered) { capture.sendRect(); since = Date.now() }
                App.capturing = hovered
            }
            onPointChanged: if (hovered) capture.sendRect()
        }
        // The page scrolled under a resting pointer: no pointer event, but the field moved.
        Connections {
            target: page
            enabled: capHover.hovered
            function onContentYChanged() { capture.sendRect() }
        }
        // The engine takes every press this field can add before the window sees it. What
        // still arrives here: a plain left or right click, which is never added (say why
        // rather than doing nothing), or a press smooly didn't receive at all, which the
        // model still adds while saying why.
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton | Qt.BackButton | Qt.ForwardButton
            readonly property int keys: Qt.ControlModifier | Qt.ShiftModifier | Qt.AltModifier | Qt.MetaModifier
            onPressed: (m) => {
                if (m.button === Qt.LeftButton || m.button === Qt.RightButton) {
                    if (!(m.modifiers & keys)) return
                }
                // A press in the same instant the pointer came in can beat the engine's capture
                // switch: add it without blaming the engine.
                App.buttons.addFromWindow(m.button, m.modifiers & keys, Date.now() - capHover.since > 250)
            }
            onClicked: (m) => {
                if ((m.button === Qt.LeftButton || m.button === Qt.RightButton) && !(m.modifiers & keys))
                    App.buttons.addCaptured(m.button === Qt.RightButton ? 2 : 1)
            }
        }
        Component.onDestruction: App.capturing = false
        // Ctrl+Tab away with the pointer resting here: the hover may not end on its own.
        onVisibleChanged: if (!visible) App.capturing = false
    }
    Caption {
        Layout.fillWidth: true
        Layout.topMargin: -6
        horizontalAlignment: Text.AlignHCenter
        text: App.engineError !== "" || (App.engineProblem.text || "") !== ""
              ? qsTr("Buttons can be added once smooly can reach your mouse (see General).")
              : qsTr("Move the pointer inside the ‘+’ field, then <b>click</b> a mouse button to add it.<br>Or <b>double-click</b>, <b>hold</b>, <b>drag</b> or <b>scroll</b> with it there to add that gesture.<br>Hold a key or another mouse button at the same time to add a combination.")
    }

    // ---- the table
    Rectangle {
        Layout.fillWidth: true
        visible: App.buttons.buttonCount > 0
        implicitHeight: table.contentHeight + 2
        radius: 8
        color: Theme.card
        border.color: Theme.line
        clip: true

        ListView {
            id: table
            x: 1; y: 1
            width: parent.width - 2
            height: contentHeight
            interactive: false
            model: App.buttons
            delegate: Loader {
                id: rowLoader
                required property int index
                required property int kind
                required property int map
                required property int slot
                required property string title
                required property var value
                required property string valueText
                required property var list
                required property string detail
                required property bool needsKey
                required property bool needsText
                required property string text
                required property int repeat
                width: ListView.view.width
                sourceComponent: kind === 0 ? headerRow : kind === 1 ? triggerRow : addRow
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Btn { text: qsTr("Options…"); onClicked: optionsLoader.active = true }
        Item { Layout.fillWidth: true }
        Btn {
            text: qsTr("Restore Defaults…")
            onClicked: confirm.ask(App.isMac ? qsTr("Put back the default buttons? Middle: flick up, down or sideways for Mission Control, App windows and Spaces. Back: Back. Forward: scroll to zoom, drag to scroll. Buttons you added are removed.")
                                             : qsTr("Put back the default buttons? Middle: flick up, down or sideways for Task View, Show desktop and desktops. Back: Back. Forward: scroll to zoom, drag to scroll. Buttons you added are removed."), qsTr("Restore"), true, function () { App.buttons.restoreDefaults() })
        }
    }

    // ---- row kinds (each row reads its own model roles through the Loader)
    Component {
        id: headerRow
        Rectangle {
            readonly property Item row: parent
            height: 28
            color: Theme.header
            Text {
                x: 12
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - 60
                elide: Text.ElideRight
                text: row.title
                color: Theme.text
                font.pixelSize: Theme.small
                font.weight: Font.DemiBold
            }
            IconButton {
                anchors.right: parent.right; anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                icon: "more"; tip: qsTr("Button options")
                onClicked: {
                    const m = row.map
                    const o = App.buttons.buttonOptions(m)
                    const items = [qsTr("Rename…"), (o.rep ? "✓ " : "") + qsTr("Keep repeating Press and Hold"), qsTr("Press and Hold after: %1").arg([qsTr("Global"), qsTr("Short"), qsTr("Normal"), qsTr("Long"), qsTr("Very long")][o.holdDly]),
                                   qsTr("Double-click speed: %1").arg([qsTr("Global"), qsTr("Fast"), qsTr("Normal"), qsTr("Relaxed"), qsTr("System")][o.dblSpd]), qsTr("Remove this button")]
                    if (o.toggle) items.splice(1, 1)
                    choiceMenu.openFor(this, items, -1, function (i) {
                        if (o.toggle && i >= 1) ++i
                        if (i === 0) prompt.ask(qsTr("Name this button"), qsTr("Shown in the table (empty = the default name)."), App.buttons.buttonName(m), function (t) { App.buttons.renameButton(m, t) })
                        else if (i === 1) App.buttons.setButtonOption(m, "rep", o.rep ? 0 : 1)
                        else if (i === 2) choiceMenu.openFor(this, [qsTr("Global setting"), qsTr("Short"), qsTr("Normal"), qsTr("Long"), qsTr("Very long")], o.holdDly, function (k) { App.buttons.setButtonOption(m, "holdDly", k) })
                        else if (i === 3) choiceMenu.openFor(this, [qsTr("Global setting"), qsTr("Fast"), qsTr("Normal"), qsTr("Relaxed"), qsTr("System")], o.dblSpd, function (k) { App.buttons.setButtonOption(m, "dblSpd", k) })
                        else if (i === 4) App.buttons.removeButton(m)
                    }.bind(this))
                }
            }
        }
    }

    Component {
        id: triggerRow
        Rectangle {
            readonly property Item row: parent
            id: tr
            height: 34 + (extra.visible ? extra.height + 6 : 0) + (repeatBox.visible ? repeatBox.height + 6 : 0)
            color: (row.index % 2) ? Theme.card : Theme.cardAlt
            readonly property var actionNames: row.list === 1 ? scrollNames : row.list === 2 ? dragNames : buttonNames
            IconButton {
                x: 10; y: 8
                visible: row.slot !== 0
                tip: qsTr("Remove %1").arg(row.title)
                onClicked: App.buttons.removeTrigger(row.map, row.slot)
            }
            Text {
                x: 36; y: 9
                width: parent.width * 0.42 - 36
                elide: Text.ElideRight
                text: row.title
                color: Theme.text
                font.pixelSize: Theme.fontSize
            }
            Rectangle { x: parent.width * 0.45; width: 1; height: parent.height; color: Theme.line }
            PopButton {
                x: parent.width * 0.45 + 10; y: 4
                width: parent.width * 0.55 - 20
                model: tr.actionNames
                label: row.title
                currentIndex: row.value
                displayText: row.valueText
                onActivated: function (i) { App.buttons.setValue(row.map, row.slot, i) }
            }
            // Shortcut capture or text, under the action: built only for the actions that take one.
            Loader {
                id: extra
                active: row.needsKey || row.needsText
                visible: active
                x: parent.width * 0.45 + 10; y: 34
                width: parent.width * 0.55 - 20
                height: 26
                sourceComponent: row.needsKey ? keyEditor : textEditor
            }
            // Press and Hold: keep firing while the button stays down.
            Check {
                id: repeatBox
                visible: row.repeat >= 0
                x: parent.width * 0.45 + 12
                y: 34 + (extra.visible ? extra.height + 6 : 0)
                width: parent.width * 0.55 - 24
                text: qsTr("Keep repeating while held")
                checked: row.repeat > 0
                enabled: row.repeat !== 2
                caption: row.repeat === 2 ? qsTr("Repeats by itself, like holding the key.") : ""
                onToggled: function (on) { App.buttons.setButtonOption(row.map, "rep", on ? 1 : 0) }
            }
            Component {
                id: keyEditor
                KeyField {
                    label: row.detail
                    onCaptured: function (packed) { App.buttons.setKey(row.map, row.slot, packed) }
                }
            }
            Component {
                id: textEditor
                Btn {
                    text: row.text !== "" ? row.text : qsTr("Set…")
                    onClicked: {
                        const v = row.value
                        const hint = v === 8 ? qsTr("Text to type:") : v === 9 ? qsTr("Program, file or URL to open:") : v === 59 ? qsTr("Command to run (no window):")
                                   : qsTr("Steps, comma-separated:  ctrl+c, wait 100, alt+tab, ctrl+v, \"text\"")
                        prompt.ask(buttonNames[v], hint, row.text, function (t) { App.buttons.setText(row.map, row.slot, t) })
                    }
                }
            }
        }
    }

    Component {
        id: addRow
        Rectangle {
            readonly property Item row: parent
            height: 30
            color: Theme.card
            Rectangle { width: parent.width; height: 1; color: Theme.line; anchors.bottom: parent.bottom }
            Text {
                id: addText
                x: 36
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("+ Add a trigger")
                color: Theme.accent
                font.pixelSize: Theme.small
                font.underline: activeFocus
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: text
                Accessible.onPressAction: pick()
                Keys.onSpacePressed: pick()
                Keys.onReturnPressed: pick()
                Keys.onEnterPressed: pick()
                function pick() {
                    const m = row.map
                    const opts = App.buttons.addableTriggers(m)
                    if (opts.length === 0) return
                    choiceMenu.openFor(addText, opts.map(function (o) { return o.title }), -1, function (i) { App.buttons.addTrigger(m, opts[i].slot) })
                }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: addText.pick() }
            }
        }
    }

    readonly property var buttonNames: App.choices("buttonActions")
    readonly property var scrollNames: App.choices("scrollActions")
    readonly property var dragNames: App.choices("dragActions")

    Loader {
        id: optionsLoader
        active: false
        sourceComponent: ButtonOptions { onClosed: optionsLoader.active = false }
        onLoaded: item.open()
    }
}
