import QtQuick
import QtQuick.Layouts
import Smooly

Page {
    // Shown when the engine can't run (macOS: no Accessibility permission; Linux: no
    // /dev/uinput), or runs but can't do its job (Linux: it may not read the mice). Silence
    // would look like smooly working while every scroll passes through untouched.
    Rectangle {
        id: trouble
        readonly property var problem: App.engineProblem
        readonly property string text: App.engineError !== "" ? App.engineError : (problem.text || "")
        Layout.fillWidth: true
        visible: text !== ""
        implicitHeight: errCol.implicitHeight + 24
        radius: 8
        color: Theme.dark ? "#3a2a1a" : "#fff4e0"
        border.color: Theme.dark ? "#7a5a2a" : "#e8c27a"
        ColumnLayout {
            id: errCol
            x: 12; y: 12; width: parent.width - 24
            spacing: 8
            Label2 { Layout.fillWidth: true; font.weight: Font.DemiBold; text: qsTr("smooly can't reach your mouse yet") }
            Caption { Layout.fillWidth: true; color: Theme.text; text: trouble.text }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Btn {
                    visible: App.isMac
                    primary: true
                    text: qsTr("Open Accessibility Settings")
                    onClicked: App.openUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility")
                }
                Btn {
                    visible: !!trouble.problem.canFix
                    primary: true
                    enabled: !App.fixingAccess
                    text: App.fixingAccess ? qsTr("Waiting for your password…") : qsTr("Allow access…")
                    onClicked: App.fixAccess()
                }
                Btn {
                    id: copyBtn
                    property bool done: false
                    visible: (trouble.problem.command || "") !== ""
                    text: done ? qsTr("Copied") : qsTr("Copy command")
                    onClicked: { App.copyText(trouble.problem.command); done = true; copyReset.restart() }
                    Timer { id: copyReset; interval: 2000; onTriggered: copyBtn.done = false }
                }
                Btn { text: qsTr("Try again"); onClicked: App.retryEngine() }
            }
            Caption {
                Layout.fillWidth: true
                text: trouble.problem.relogin ? qsTr("After logging back in, smooly starts working by itself.")
                    : qsTr("smooly checks again by itself, and starts working as soon as it has access.")
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3
            Label2 { text: qsTr("Enable smooly"); font.weight: Font.DemiBold; font.pixelSize: Theme.title }
            Caption {
                Layout.fillWidth: true
                text: App.platform === "Windows" ? qsTr("Turn it off to give your mouse straight back. Shortcut: Ctrl+Alt+Shift+S")
                                                 : qsTr("Turn it off to give your mouse straight back. From a shell or a shortcut: smooly&nbsp;‑‑toggle")
            }
        }
        Switch2 { Accessible.name: qsTr("Enable smooly"); checked: !!S.enabled; onToggled: function (on) { S.enabled = on ? 1 : 0 } }
    }
    Divider {}

    Check {
        key: "startup"
        text: App.isMac ? qsTr("Open at login") : App.platform === "Windows" ? qsTr("Start with Windows") : qsTr("Start when you log in")
        caption: App.isMac ? qsTr("smooly starts quietly in the menu bar.") : qsTr("smooly starts quietly in the tray.")
    }
    Check {
        visible: App.caps.autoUpdate
        key: "autoUpdate"
        text: qsTr("Check for updates")
        caption: qsTr("smooly checks once a day and asks before installing a new version.")
    }
    Choice { key: "lang"; text: qsTr("Language:"); minWidth: 170 }
    Divider {}

    SectionTitle { text: qsTr("Profiles") }
    Caption {
        Layout.fillWidth: true
        text: qsTr("A profile is a full set of scrolling, pointer and button settings. The Apps page picks one per app or per mouse. The pages here show and change the profile picked below.")
    }
    Flow {
        Layout.fillWidth: true
        spacing: 8
        Label2 { text: qsTr("Editing:"); height: Theme.controlHeight; verticalAlignment: Text.AlignVCenter }
        PopButton {
            model: App.profiles
            label: qsTr("Editing:")
            currentIndex: App.editProfile
            onActivated: function (i) { App.editProfile = i }
        }
        Btn {
            text: qsTr("New…")
            enabled: App.profiles.length < 12
            onClicked: prompt.ask(qsTr("New profile"), qsTr("Name. It starts as a copy of the profile shown now."), "", function (t) { if (t.trim() !== "") App.createProfile(t) })
        }
        Btn {
            text: qsTr("Rename…")
            visible: App.editProfile > 0
            onClicked: prompt.ask(qsTr("Rename profile"), qsTr("Name:"), App.profiles[App.editProfile], function (t) { if (t.trim() !== "") App.renameProfile(t) })
        }
        Btn {
            text: qsTr("Delete…")
            danger: true
            visible: App.editProfile > 0
            onClicked: confirm.ask(qsTr("Delete the profile “%1”? Apps using it go back to Main.").arg(App.profiles[App.editProfile]), qsTr("Delete"), true, function () { App.deleteProfile() })
        }
    }
    Divider {}

    SectionTitle { text: qsTr("Backup") }
    Flow {
        Layout.fillWidth: true
        spacing: 8
        Btn { text: qsTr("Back up settings…"); onClicked: backup(true) }
        Btn { text: qsTr("Restore…"); onClicked: backup(false) }
    }
    Caption { Layout.fillWidth: true; text: qsTr("The backup is smooly's own config.ini, so it stays readable. Restoring replaces every setting.") }
    Btn {
        text: qsTr("Reset all settings…")
        danger: true
        onClicked: confirm.ask(qsTr("Reset every setting to how smooly starts fresh? Scrolling, buttons, pointer, cursor theme, the Apps list and all profiles go back to their defaults. Starting at login stays as it is."),
                               qsTr("Reset"), true, function () {
                                   const err = App.resetAllSettings()
                                   toast.show(err !== "" ? err : qsTr("All settings reset. The previous ones are kept as config.ini.bak."))
                               })
    }

    Divider {}
    SectionTitle { text: qsTr("Status") }
    Caption { id: statusText; Layout.fillWidth: true; textFormat: Text.PlainText; text: App.status() }
    Btn {
        text: qsTr("Copy diagnostics")
        onClicked: { App.copyText(App.diagnostics()); toast.show(qsTr("Copied")) }
    }
    Caption {
        Layout.fillWidth: true
        text: qsTr("The report excludes app names, rules, paths and profile names.")
    }
    function refreshStatus() {
        if (!visible) return
        statusText.text = App.status()
        if (details.checked) detailText.text = App.engineDetails()
    }
    onVisibleChanged: if (visible && statusText) refreshStatus()
    Check { id: details; text: qsTr("Technical details"); onToggled: (on) => checked = on }
    Caption {
        Layout.fillWidth: true
        id: detailText
        visible: details.checked
        textFormat: Text.PlainText
        onVisibleChanged: if (visible) text = App.engineDetails()
    }
    // Refreshed when it could have changed, never on a timer.
    Connections {
        target: App
        function onProfilesChanged() { refreshStatus() }
        function onEngineProblemChanged() { refreshStatus() }
        function onMasterChanged() { refreshStatus() }
        function onDevicesChanged() { refreshStatus() }
        function onFrontAppChanged() { refreshStatus() }
        function onEngineErrorChanged() { refreshStatus() }
    }

    function backup(saving) {
        const f = App.pickSettingsFile(saving)
        if (f.toString() === "") return
        const err = saving ? App.exportSettings(f) : App.importSettings(f)
        toast.show(err !== "" ? err : saving ? qsTr("Settings backed up.") : qsTr("Settings restored."))
    }
}
