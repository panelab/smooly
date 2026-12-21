import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    Caption {
        Layout.fillWidth: true
        text: qsTr("Leave apps alone that handle the mouse themselves (games, CAD, 3D), or give an app or a mouse its own profile. An app is matched by its %1; * and ? work as wildcards.").arg(App.caps.appRuleHint)
    }
    Caption {
        Layout.fillWidth: true
        text: qsTr("For fast image zoom, choose Native. Whole notches keep acceleration without splitting steps.")
    }
    Check {
        key: "onlyListed"
        text: qsTr("Only act in apps on this list")
        caption: qsTr("Every other app gets your mouse untouched.")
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
            text: qsTr("No apps yet")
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
                    tip: qsTr("Remove %1").arg(rowItem.pattern)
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
                    label: rowItem.pattern
                    currentIndex: rowItem.mode
                    displayText: rowItem.modeText
                    onActivated: function (i) { App.apps.setMode(rowItem.index, i) }
                }
            }
        }
    }

    Flow {
        Layout.fillWidth: true
        spacing: 8
        Btn {
            id: runningBtn
            text: qsTr("Add a running app…")
            onClicked: {
                const apps = App.runningApps()
                if (apps.length === 0) { toast.show(qsTr("No other apps with a window were found.")); return }
                choiceMenu.openFor(runningBtn, apps, -1, function (i) { const err = App.apps.add(apps[i], 0); if (err) toast.show(err) })
            }
        }
        Btn {
            text: qsTr("Add a rule…")
            onClicked: prompt.ask(qsTr("Add an app"), App.platform === "Windows"
                                  ? qsTr("program.exe, class:WindowClass, title:*words*, or a full path.")
                                  : qsTr("The app's %1. * and ? work as wildcards.").arg(App.caps.appRuleHint),
                                  "", function (t) { if (t.trim() === "") return; const err = App.apps.add(t, 0); if (err) toast.show(err) })
        }
        Btn {
            id: miceBtn
            visible: App.caps.deviceRules
            text: qsTr("Add a mouse…")
            onClicked: {
                const mice = App.mice()
                if (mice.length === 0) { toast.show(qsTr("No mouse was found.")); return }
                choiceMenu.openFor(miceBtn, mice.map(function (m) { return m.name }), -1, function (i) {
                    const err = App.apps.add("device:" + mice[i].id, 3)
                    toast.show(err ? err : qsTr("Pick a profile for it in the list."))
                })
            }
        }
    }
    Caption {
        visible: App.caps.deviceRules
        Layout.fillWidth: true
        text: qsTr("A mouse on the list switches to its profile while you use it.")
    }
}
