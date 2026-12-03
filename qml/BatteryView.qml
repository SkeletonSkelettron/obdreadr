pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import ObdReadr

// The battery test around starting the engine.
Item {
    id: view

    readonly property var test: ObdSession.batteryTest
    readonly property string phase: test.phase !== undefined ? test.phase : "idle"
    readonly property bool testing: phase === "resting" || phase === "crank" || phase === "running"
    // The automatic test at every start, rather than one the user started.
    readonly property bool automatic: test.auto === true
    readonly property var history: ObdSession.batteryHistory
    readonly property var colors: ({ ok: "#A5D6A7", watch: "#FFE082", bad: "#EF9A9A" })
    readonly property var verdictNames: ({ ok: qsTr("OK"), watch: qsTr("Watch"), bad: qsTr("Weak") })

    component Result: RowLayout {
        id: result

        required property string label
        required property string hint
        required property string value
        required property string verdict

        Layout.fillWidth: true
        spacing: 10

        Rectangle {
            implicitWidth: 12
            implicitHeight: 12
            radius: 6
            color: result.verdict !== "" ? view.colors[result.verdict] : "#9E9E9E"
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            Label {
                Layout.fillWidth: true
                text: result.label
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                opacity: 0.65
                text: result.hint
            }
        }
        ColumnLayout {
            spacing: 0
            Label {
                Layout.alignment: Qt.AlignRight
                font.pixelSize: 18
                font.weight: Font.Medium
                font.features: { "tnum": 1 }
                color: result.verdict !== "" ? view.colors[result.verdict] : Material.foreground
                text: result.value !== "" ? result.value : "–"
            }
            Label {
                Layout.alignment: Qt.AlignRight
                visible: result.verdict !== ""
                font.pixelSize: 12
                color: result.verdict !== "" ? view.colors[result.verdict] : Material.foreground
                text: result.verdict !== "" ? view.verdictNames[result.verdict] : ""
            }
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight + 24
        ScrollIndicator.vertical: ScrollIndicator {}

        ColumnLayout {
            id: column
            x: 12
            y: 12
            width: flick.width - 24
            spacing: 12

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.75
                font.pixelSize: 12
                text: qsTr("Measures the battery while the engine starts: its voltage at rest, how far it drops while the starter turns, and whether the alternator charges afterwards. This happens by itself at every start while the app is connected with the engine off (connect before you turn the key), and each start is kept below. To test now, switch the engine off and leave the ignition on, press Start, and start the engine when asked.")
            }

            Card {
                Layout.fillWidth: true
                padding: 16

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 8

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        font.pixelSize: view.phase === "crank" && !view.automatic ? 30 : 18
                        font.weight: Font.Medium
                        color: view.phase === "crank" && !view.automatic ? "#FFE082" : Material.foreground
                        text: view.automatic && view.phase === "resting" ? qsTr("Engine off: measuring the battery at rest…")
                              : view.automatic && view.phase === "crank" ? qsTr("Waiting for the start: it will be measured")
                              : view.phase === "resting" ? qsTr("Measuring the resting voltage… do not start yet")
                              : view.phase === "crank" ? qsTr("Start the engine now")
                              : view.phase === "running" ? qsTr("Engine running: measuring the charging voltage…")
                              : view.phase === "done" ? qsTr("Done")
                              : qsTr("Ready")
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        visible: view.testing && view.test.volts !== ""
                        font.pixelSize: 40
                        font.weight: Font.Medium
                        color: "#90CAF9"
                        text: view.test.volts !== undefined ? view.test.volts : ""
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: view.test.message !== undefined && view.test.message !== ""
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        opacity: 0.8
                        text: view.test.message !== undefined ? view.test.message : ""
                    }
                    Button {
                        Layout.alignment: Qt.AlignHCenter
                        highlighted: !view.testing
                        enabled: view.testing || ObdSession.state === ObdSession.Running
                        text: view.testing ? qsTr("Cancel") : view.phase === "done" ? qsTr("Test again") : qsTr("Start")
                        onClicked: view.testing ? ObdSession.cancelBatteryTest() : ObdSession.startBatteryTest()
                    }
                }
            }

            Card {
                Layout.fillWidth: true
                visible: view.phase !== "idle"
                padding: 14

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 12

                    Result {
                        label: qsTr("At rest")
                        hint: qsTr("Engine off, ignition on. 12.4 V or more is a charged battery.")
                        value: view.test.rest !== undefined ? view.test.rest : ""
                        verdict: view.test.restVerdict !== undefined ? view.test.restVerdict : ""
                    }
                    Result {
                        label: qsTr("While cranking")
                        hint: qsTr("The lowest voltage while the starter turns. Under 9.6 V the battery is weak or the cable connections are poor.")
                        value: view.test.cranking !== undefined ? view.test.cranking : ""
                        verdict: view.test.crankVerdict !== undefined ? view.test.crankVerdict : ""
                    }
                    Result {
                        label: qsTr("Charging")
                        hint: qsTr("5–10 s after the start. 13.5–14.8 V means the alternator charges.")
                        value: view.test.charging !== undefined ? view.test.charging : ""
                        verdict: view.test.chargeVerdict !== undefined ? view.test.chargeVerdict : ""
                    }
                }
            }

            // Every start ---------------------------------------------------
            Card {
                Layout.fillWidth: true
                visible: view.history.length > 0
                padding: 14

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            font.pixelSize: 16
                            font.weight: Font.Medium
                            text: qsTr("Every start")
                        }
                        Button {
                            flat: true
                            text: qsTr("Clear")
                            onClicked: clearDialog.open()
                        }
                    }

                    // Rest and cranking over time, oldest on the left.
                    RowLayout {
                        Layout.fillWidth: true
                        visible: view.history.length > 1
                        spacing: 14
                        Repeater {
                            model: [{ name: qsTr("At rest"), color: "#90CAF9", dash: false },
                                    { name: qsTr("While cranking"), color: "#FFCC80", dash: true }]
                            delegate: RowLayout {
                                id: key

                                required property var modelData

                                spacing: 6
                                Canvas {
                                    implicitWidth: 18
                                    implicitHeight: 8
                                    onPaint: {
                                        const ctx = getContext("2d")
                                        ctx.strokeStyle = key.modelData.color
                                        ctx.lineWidth = 2
                                        ctx.setLineDash(key.modelData.dash ? [3, 2] : [])
                                        ctx.beginPath()
                                        ctx.moveTo(0, 4)
                                        ctx.lineTo(18, 4)
                                        ctx.stroke()
                                    }
                                }
                                Label {
                                    font.pixelSize: 12
                                    color: Theme.muted
                                    text: key.modelData.name
                                }
                            }
                        }
                    }
                    Canvas {
                        id: chart
                        Layout.fillWidth: true
                        Layout.preferredHeight: 120
                        visible: view.history.length > 1

                        property var points: view.history

                        onPointsChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            const list = chart.points.slice().reverse()
                            if (list.length < 2)
                                return
                            const lo = 8, hi = 13.5
                            const left = 34, right = width - 4, top = 4, bottom = height - 4
                            const y = v => bottom - (Math.min(Math.max(v, lo), hi) - lo) / (hi - lo) * (bottom - top)
                            const x = i => left + i / (list.length - 1) * (right - left)
                            ctx.font = "11px sans-serif"
                            ctx.fillStyle = Theme.muted
                            ctx.strokeStyle = Theme.border
                            ctx.lineWidth = 1
                            for (const v of [9.6, 12.4]) {
                                ctx.beginPath()
                                ctx.moveTo(left, y(v))
                                ctx.lineTo(right, y(v))
                                ctx.stroke()
                                ctx.fillText(v.toFixed(1), 0, y(v) + 4)
                            }
                            const line = (key, color, dash) => {
                                ctx.strokeStyle = color
                                ctx.fillStyle = color
                                ctx.lineWidth = 2
                                ctx.setLineDash(dash)
                                ctx.beginPath()
                                let started = false
                                for (let i = 0; i < list.length; ++i) {
                                    const v = list[i][key]
                                    if (v < 0) { started = false; continue }
                                    if (started) ctx.lineTo(x(i), y(v))
                                    else ctx.moveTo(x(i), y(v))
                                    started = true
                                }
                                ctx.stroke()
                                ctx.setLineDash([])
                                for (let i = 0; i < list.length; ++i) {
                                    const v = list[i][key]
                                    if (v >= 0) ctx.fillRect(x(i) - 2, y(v) - 2, 4, 4)
                                }
                            }
                            line("restValue", "#90CAF9", [])
                            line("crankValue", "#FFCC80", [3, 2])
                        }
                    }

                    Repeater {
                        model: view.history

                        delegate: ColumnLayout {
                            id: start

                            required property var modelData

                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                Layout.fillWidth: true
                                font.pixelSize: 12
                                color: Theme.muted
                                text: [start.modelData.date,
                                       start.modelData.temperature === "cold" ? qsTr("cold engine")
                                       : start.modelData.temperature === "warm" ? qsTr("warm engine") : "",
                                       start.modelData.auto ? qsTr("by itself") : qsTr("test")]
                                      .filter(part => part !== "").join(" · ")
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 12
                                Repeater {
                                    model: [{ value: start.modelData.rest, verdict: start.modelData.restVerdict, label: qsTr("rest") },
                                            { value: start.modelData.crank, verdict: start.modelData.crankVerdict, label: qsTr("crank") },
                                            { value: start.modelData.charge, verdict: start.modelData.chargeVerdict, label: qsTr("charge") }]
                                    delegate: Label {
                                        id: reading

                                        required property var modelData

                                        Layout.fillWidth: true
                                        Layout.preferredWidth: 1
                                        font.features: { "tnum": 1 }
                                        color: reading.modelData.verdict !== "" ? view.colors[reading.modelData.verdict] : Theme.muted
                                        text: reading.modelData.label + " " + (reading.modelData.value !== "" ? reading.modelData.value : "–")
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: clearDialog
        Material.background: Theme.card
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 420) // the overlay
        modal: true
        title: qsTr("Clear the battery history?")
        footer: ConfirmButtons {}

        contentItem: Label {
            wrapMode: Text.Wrap
            text: qsTr("Every measured start is deleted.")
        }

        onAccepted: ObdSession.clearBatteryHistory()
    }
}
