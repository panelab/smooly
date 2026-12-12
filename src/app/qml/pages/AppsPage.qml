import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import Smooly

Page {
    Caption {
        Layout.fillWidth: true
        text: "Leave apps alone that handle the mouse themselves (games, CAD, 3D), or give an app or a mouse its own profile. "
              + "An app is matched by its " + App.caps.appRuleHint + "; * and ? work as wildcards."
    }
    Check {
        key: "onlyListed"
        text: "Only act in apps on this list"
        caption: "Every other app gets your mouse untouched."
    }

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: Math.max(48, list.contentHeight + 2)
        radius: 8
        color: Theme.card
        border.color: Theme.line
        clip: true
        Text {
            anchors.centerIn: parent
            visible: list.count === 0
            text: "No apps yet"
            color: Theme.text2
            font.pixelSize: Theme.fontSize
        }
        ListView {
            id: list
            x: 1; y: 1; width: parent.width - 2; height: contentHeight
            interactive: false
            model: App.apps
            delegate: Rectangle {
                id: rowItem
                required property int index
                required property string pattern
                required property int mode
                required property string modeText
                required property string ruleKind
                width: ListView.view.width
                height: 36
                color: (index % 2) ? Theme.card : Theme.cardAlt
                IconButton {
                    x: 10; anchors.verticalCenter: parent.verticalCenter
                    tip: "Remove " + rowItem.pattern
                    onClicked: App.apps.remove(rowItem.index)
                }
                Text {
                    x: 36; anchors.verticalCenter: parent.verticalCenter
                    width: parent.width * 0.48 - 36
                    elide: Text.ElideMiddle
                    text: (rowItem.ruleKind === "mouse" ? "🖱 " : "") + rowItem.pattern
                    color: Theme.text
                    font.pixelSize: Theme.fontSize
                }
                PopButton {
                    x: parent.width * 0.5; anchors.verticalCenter: parent.verticalCenter
                    width: parent.width * 0.5 - 12
                    model: App.apps.modeChoices()
                    currentIndex: rowItem.mode
                    displayText: rowItem.modeText
                    onActivated: function (i) { App.apps.setMode(rowItem.index, i) }
                }
            }
        }
    }

    RowLayout {
        spacing: 8
        Btn {
            id: runningBtn
            text: "Add a running app…"
            onClicked: {
                const apps = App.runningApps()
                if (apps.length === 0) { toast.show("No other apps with a window were found."); return }
                choiceMenu.openFor(runningBtn, apps, -1, function (i) { App.apps.add(apps[i], 0) })
            }
        }
        Btn {
            text: "Add a rule…"
            onClicked: prompt.ask("Add an app", App.platform === "Windows"
                                  ? "program.exe, class:WindowClass, title:*words*, or a full path."
                                  : "The app's " + App.caps.appRuleHint + ". * and ? work as wildcards.",
                                  "", function (t) { if (t.trim() !== "" && !App.apps.add(t, 0)) toast.show("That one is already on the list.") })
        }
        Btn {
            id: miceBtn
            visible: App.caps.deviceRules
            text: "Add a mouse…"
            onClicked: {
                const mice = App.mice()
                if (mice.length === 0) { toast.show("No mouse was found."); return }
                choiceMenu.openFor(miceBtn, mice.map(function (m) { return m.name }), -1, function (i) {
                    App.apps.add("device:" + mice[i].id, 3)
                    toast.show("Pick a profile for it in the list.")
                })
            }
        }
    }
    Caption {
        visible: App.caps.deviceRules
        Layout.fillWidth: true
        text: "A mouse on the list switches to its profile while you use it."
    }
}
