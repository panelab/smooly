import QtQuick
import QtQuick.Layouts
import Smooly

ColumnLayout {
    Layout.fillWidth: true
    spacing: Theme.rowGap
    Flow {
        Layout.fillWidth: true
        spacing: 6
        Repeater {
            model: [qsTr("Natural"), qsTr("Responsive"), qsTr("Smooth"), qsTr("Precision", "preset"), qsTr("Restore defaults")]
            Btn {
                required property int index
                required property string modelData
                text: modelData
                onClicked: {
                    App.scrollPreset(index)
                    preview.reset()
                    preview.turn(1)
                }
            }
        }
    }
    Caption {
        Layout.fillWidth: true
        text: qsTr("Presets change speed, glide, acceleration and precision. Scroll here to compare.")
    }
    Rectangle {
        id: preview
        Layout.fillWidth: true
        implicitHeight: 106
        color: Theme.card
        radius: 8
        border.color: activeFocus ? Theme.accent : Theme.line
        property real before: 0
        property real after: 0
        property double last: 0
        property double frameTime: 0
        function reset() {
            clock.stop()
            last = before = after = 0
        }
        function turn(n) {
            if (!n) return
            const now = Date.now()
            before += n * 48
            after += App.previewNotch(n, Math.max(0, now - last))
            last = now
            if (!clock.running && App.previewMoving()) {
                frameTime = now
                clock.start()
            }
        }
        Timer {
            id: clock
            interval: 16
            repeat: true
            onTriggered: {
                const now = Date.now()
                preview.after += App.previewStep(Math.max(1, now - preview.frameTime))
                preview.frameTime = now
                if (!App.previewMoving()) stop()
            }
        }
        Row {
            anchors.fill: parent
            anchors.margins: 8
            spacing: 8
            Repeater {
                model: [qsTr("Native (unsmoothed)"), "smooly"]
                Column {
                    required property string modelData
                    required property int index
                    width: (parent.width - 8) / 2
                    spacing: 4
                    Caption { text: parent.modelData; width: parent.width; horizontalAlignment: Text.AlignHCenter }
                    Item {
                        id: lane
                        width: parent.width
                        height: 66
                        clip: true
                        readonly property real offset: parent.index ? preview.after : preview.before
                        readonly property bool smooth: parent.index === 1
                        Column {
                            width: parent.width
                            y: -(parent.offset - Math.floor(parent.offset / 24) * 24)
                            Repeater {
                                model: 4
                                Rectangle {
                                    required property int index
                                    width: parent.width
                                    height: 24
                                    color: Theme.cardAlt
                                    readonly property int number: 50 + index + Math.floor(lane.offset / 24)
                                    Text {
                                        x: 8; anchors.verticalCenter: parent.verticalCenter
                                        text: parent.number
                                        font.pixelSize: Theme.small; color: Theme.text2
                                    }
                                    Rectangle {
                                        x: 46; anchors.verticalCenter: parent.verticalCenter
                                        height: 5; radius: 2
                                        width: (parent.width - 56) * (0.5 + 0.5 * Math.abs(Math.sin(parent.number)))
                                        color: lane.smooth ? Theme.accent : Theme.text2
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: (event) => {
                preview.turn(event.pixelDelta.y ? -event.pixelDelta.y / 48 : -event.angleDelta.y / 120)
                event.accepted = true
            }
        }
        border.width: activeFocus ? 2 : 1
        activeFocusOnTab: true
        Accessible.name: qsTr("Smooth scrolling")
        Keys.onUpPressed: turn(-1)
        Keys.onDownPressed: turn(1)
    }
}
