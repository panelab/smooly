import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import Smooly

Page {
    // Shown when the engine can't run (Linux: no access to the input devices; macOS: no
    // Accessibility permission). Everything else on the page still works.
    Rectangle {
        Layout.fillWidth: true
        visible: App.engineError !== ""
        implicitHeight: errCol.implicitHeight + 24
        radius: 8
        color: Theme.dark ? "#3a2a1a" : "#fff4e0"
        border.color: Theme.dark ? "#7a5a2a" : "#e8c27a"
        ColumnLayout {
            id: errCol
            x: 12; y: 12; width: parent.width - 24
            spacing: 8
            Label2 { Layout.fillWidth: true; font.weight: Font.DemiBold; text: "smooly can't reach your mouse yet" }
            Caption { Layout.fillWidth: true; color: Theme.text; text: App.engineError }
            RowLayout {
                spacing: 8
                Btn {
                    visible: App.isMac
                    primary: true
                    text: "Open Accessibility Settings"
                    onClicked: App.openUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility")
                }
                Btn { text: "Try again"; onClicked: App.retryEngine() }
            }
            Caption { visible: App.isMac; Layout.fillWidth: true; text: "smooly checks again by itself when you come back to this window." }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3
            Label2 { text: "Enable smooly"; font.weight: Font.DemiBold; font.pixelSize: Theme.title }
            Caption {
                Layout.fillWidth: true
                text: App.platform === "Windows" ? "Turn it off to give your mouse straight back. Shortcut: Ctrl+Alt+Shift+S"
                                                 : "Turn it off to give your mouse straight back. From a shell or a shortcut: smooly&nbsp;‑‑toggle"
            }
        }
        Switch2 { Accessible.name: "Enable smooly"; checked: !!S.enabled; onToggled: function (on) { S.enabled = on ? 1 : 0 } }
    }
    Divider {}

    Check {
        key: "startup"
        text: App.isMac ? "Open at login" : App.platform === "Windows" ? "Start with Windows" : "Start when you log in"
        caption: "smooly starts quietly in the " + (App.isMac ? "menu bar" : "tray") + "."
    }
    Check {
        visible: App.caps.autoUpdate
        key: "autoUpdate"
        text: "Check for updates"
        caption: App.isMac ? "smooly checks once a day and asks before installing a new version."
                           : "smooly looks for a new release on GitHub a little after it starts."
    }
    Divider {}

    SectionTitle { text: "Profiles" }
    Caption {
        Layout.fillWidth: true
        text: "A profile is a full set of scrolling, pointer and button settings. The Apps page picks one per app or per mouse. The pages here show and change the profile picked below."
    }
    RowLayout {
        spacing: 8
        Label2 { text: "Editing:" }
        PopButton {
            model: App.profiles
            currentIndex: App.editProfile
            onActivated: function (i) { App.editProfile = i }
        }
        Btn {
            text: "New…"
            enabled: App.profiles.length < 12
            onClicked: prompt.ask("New profile", "Name. It starts as a copy of the profile shown now.", "", function (t) { if (t.trim() !== "") App.createProfile(t) })
        }
        Btn {
            text: "Rename…"
            visible: App.editProfile > 0
            onClicked: prompt.ask("Rename profile", "Name:", App.profiles[App.editProfile], function (t) { if (t.trim() !== "") App.renameProfile(t) })
        }
        Btn {
            text: "Delete…"
            danger: true
            visible: App.editProfile > 0
            onClicked: confirm.ask("Delete the profile “" + App.profiles[App.editProfile] + "”? Apps using it go back to Main.", "Delete", true, function () { App.deleteProfile() })
        }
    }
    Divider {}

    SectionTitle { text: "Backup" }
    RowLayout {
        spacing: 8
        Btn { text: "Back up settings…"; onClicked: { fileDlg.saving = true; fileDlg.open() } }
        Btn { text: "Restore…"; onClicked: { fileDlg.saving = false; fileDlg.open() } }
    }
    Caption { Layout.fillWidth: true; text: "The backup is smooly's own config.ini, so it stays readable. Restoring replaces every setting." }

    Divider {}
    SectionTitle { text: "Status" }
    Caption { id: statusText; Layout.fillWidth: true; color: Theme.text2; text: App.status() }
    // Refreshed when it could have changed, never on a timer.
    Connections {
        target: App
        function onDevicesChanged() { statusText.text = App.status() }
        function onFrontAppChanged() { if (statusText.visible) statusText.text = App.status() }
        function onEngineErrorChanged() { statusText.text = App.status() }
    }

    FileDialog {
        id: fileDlg
        property bool saving: true
        fileMode: saving ? FileDialog.SaveFile : FileDialog.OpenFile
        nameFilters: ["smooly settings (*.ini)", "All files (*)"]
        defaultSuffix: "ini"
        currentFile: saving ? "file:smooly-settings.ini" : ""
        onAccepted: {
            const err = saving ? App.exportSettings(selectedFile) : App.importSettings(selectedFile)
            toast.show(err !== "" ? err : saving ? "Settings backed up." : "Settings restored.")
        }
    }
}
