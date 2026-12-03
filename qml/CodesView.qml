pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import ObdReadr

// Diagnostic trouble codes: read them, clear them (mode 04), look any code
// up by hand and search the web for one.
Item {
    id: page

    readonly property bool running: ObdSession.state === ObdSession.Running
    readonly property var kindColors: ({ stored: Theme.bad, pending: Theme.warn, permanent: Theme.purple })
    readonly property var kindNames: ({ stored: qsTr("Stored"), pending: qsTr("Pending"), permanent: qsTr("Permanent") })
    readonly property color statusColor: ObdSession.milOn || ObdSession.dtcCodes.length > 0 ? Theme.orange : Theme.good

    // Where a code's description comes from, when that matters: a maker's
    // own definition, or none for this make.
    function sourceText(code) {
        if ((code.make ?? "") !== "")
            return qsTr("Definition for %1").arg(code.make)
        if (code.makerSpecific === true && code.found !== true)
            return (code.carMake ?? "") !== "" ? qsTr("Specific to the maker; not in the list for %1.").arg(code.carMake)
                                              : qsTr("Specific to the maker: set the make on the Car tab.")
        return ""
    }

    function searchOnline(code) {
        Qt.openUrlExternally(ObdSession.codeSearchUrl(code))
    }

    Component.onCompleted: {
        if (page.running && !ObdSession.dtcRead)
            ObdSession.readCodes()
    }

    ListView {
        id: list
        anchors.fill: parent
        clip: true
        spacing: 8
        model: ObdSession.dtcCodes
        ScrollIndicator.vertical: ScrollIndicator {}

        header: Pane {
            width: list.width
            padding: 12

            ColumnLayout {
                width: parent.width
                spacing: 12

                Card {
                    Layout.fillWidth: true
                    padding: 14

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Rectangle {
                                implicitWidth: 14
                                implicitHeight: 14
                                radius: 7
                                visible: ObdSession.dtcRead
                                color: page.statusColor
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.pixelSize: 15
                                color: ObdSession.dtcRead ? page.statusColor : Material.foreground
                                text: ObdSession.dtcStatus !== "" ? ObdSession.dtcStatus
                                      : page.running ? qsTr("Press Read to ask the car for its fault codes.")
                                      : qsTr("Connect to the car to read its fault codes.")
                            }
                            BusyIndicator {
                                implicitWidth: 32
                                implicitHeight: 32
                                running: ObdSession.dtcBusy
                                visible: running
                            }
                        }
                        // Wraps, so the longer Georgian names show in full.
                        Flow {
                            Layout.fillWidth: true
                            spacing: 4
                            Button {
                                highlighted: true
                                text: qsTr("Read")
                                enabled: page.running && !ObdSession.dtcBusy
                                onClicked: ObdSession.readCodes()
                            }
                            Button {
                                flat: true
                                text: qsTr("Clear codes…")
                                enabled: page.running && !ObdSession.dtcBusy && ObdSession.dtcRead
                                onClicked: confirm.open()
                            }
                            Button {
                                flat: true
                                text: qsTr("History…")
                                enabled: ObdSession.dtcHistory.length > 0
                                onClicked: historyDialog.open()
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Button {
                                flat: true
                                text: qsTr("Report for a mechanic…")
                                enabled: !ObdSession.reportBusy
                                onClicked: ObdSession.makeReport()
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: text !== ""
                                wrapMode: Text.Wrap
                                font.pixelSize: 12
                                color: Theme.muted
                                text: ObdSession.reportStatus
                            }
                        }
                    }
                }

                // Any code by hand, e.g. one a garage or another reader gave.
                Card {
                    id: lookupCard

                    property var result: ({})

                    function refresh() {
                        lookupCard.result = ObdSession.lookupCode(lookupField.text)
                    }

                    Layout.fillWidth: true
                    padding: 14

                    Connections {
                        target: ObdSession
                        function onCarChanged() { lookupCard.refresh() }
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 6

                        TextField {
                            id: lookupField
                            Layout.fillWidth: true
                            placeholderText: qsTr("Look up a code, e.g. P0420")
                            inputMethodHints: Qt.ImhPreferUppercase | Qt.ImhNoPredictiveText
                            onTextChanged: lookupCard.refresh()
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: lookupField.text.trim() !== "" && lookupCard.result.valid !== true
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            color: Theme.muted
                            text: qsTr("A code is a letter (P, B, C or U) and four characters, e.g. P0420.")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            visible: lookupCard.result.valid === true
                            spacing: 14
                            Label {
                                Layout.alignment: Qt.AlignTop
                                font.pixelSize: 20
                                font.weight: Font.Medium
                                font.family: "monospace"
                                color: Theme.accent
                                text: lookupCard.result.code ?? ""
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: lookupCard.result.description ?? ""
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: text !== ""
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 12
                                    color: Theme.muted
                                    text: lookupCard.result.valid === true ? page.sourceText(lookupCard.result) : ""
                                }
                            }
                        }
                        Button {
                            visible: lookupCard.result.valid === true
                            flat: true
                            text: qsTr("Search online")
                            onClicked: page.searchOnline(lookupCard.result.code)
                        }
                    }
                }
            }
        }

        delegate: Card {
            id: codeItem

            required property var modelData
            readonly property color kindColor: page.kindColors[modelData.kind]
            // The freeze frame belongs to the stored code that saved it.
            readonly property bool hasFrame: modelData.kind === "stored"
                                             && ObdSession.freezeFrame.code === modelData.code

            x: 12
            width: list.width - 24
            padding: 12

            RowLayout {
                anchors.fill: parent
                spacing: 14

                Label {
                    Layout.alignment: Qt.AlignTop
                    font.pixelSize: 20
                    font.weight: Font.Medium
                    font.family: "monospace"
                    color: codeItem.kindColor
                    text: codeItem.modelData.code
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Qt.tint(codeItem.kindColor, "#99ffffff")
                        text: codeItem.modelData.description
                    }
                    Label {
                        font.pixelSize: 12
                        color: codeItem.kindColor
                        opacity: 0.8
                        text: page.kindNames[codeItem.modelData.kind]
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: Theme.muted
                        text: page.sourceText(codeItem.modelData)
                    }
                    Button {
                        Layout.leftMargin: -8
                        flat: true
                        text: qsTr("Search online")
                        onClicked: page.searchOnline(codeItem.modelData.code)
                    }
                    Label {
                        Layout.topMargin: 8
                        Layout.fillWidth: true
                        visible: codeItem.hasFrame
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        font.weight: Font.Medium
                        color: Theme.info
                        text: qsTr("Freeze frame: the engine when the code was stored")
                    }
                    Repeater {
                        model: codeItem.hasFrame ? ObdSession.freezeFrame.values : []
                        delegate: RowLayout {
                            id: frameRow
                            required property var modelData
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                opacity: 0.75
                                text: frameRow.modelData.name
                            }
                            Label {
                                font.pixelSize: 12
                                font.weight: Font.Medium
                                color: Theme.info
                                text: frameRow.modelData.value
                            }
                        }
                    }
                }
            }
        }

        footer: Label {
            width: list.width
            padding: 16
            wrapMode: Text.Wrap
            opacity: 0.6
            font.pixelSize: 12
            text: qsTr("Stored codes turned the check engine light on. Pending codes were seen once and wait for confirmation. Permanent codes stay until the car itself finds the fault gone; clearing does not remove them. Codes starting P1, B1, C1 or U1 are specific to the car's maker, so they are looked up for the make on the Car tab. Descriptions come from the dtc-database list (MIT licence).")
        }
    }

    Dialog {
        id: confirm
        Material.background: Theme.card
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(page.width - 32, 420)
        modal: true
        title: qsTr("Clear the fault codes?")
        footer: ConfirmButtons {}

        // As the content item, so that the wrapped text does not make a binding loop.
        contentItem: Label {
            wrapMode: Text.Wrap
            text: qsTr("This turns the check engine light off and erases the stored codes and their freeze frame data. The readiness monitors reset too, so the car needs some driving before an emissions inspection. If the fault is still there, the code comes back.\n\nSwitch the engine off and leave the ignition on.")
        }

        onAccepted: ObdSession.clearCodes()
    }

    Dialog {
        id: historyDialog
        Material.background: Theme.card
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 24, 520) // the overlay
        height: Math.min(parent.height - 48, 720)
        modal: true
        title: qsTr("Fault code history")
        footer: ConfirmButtons {
            acceptText: qsTr("Clear history")
            rejectText: qsTr("Close")
            onAccepted: clearHistoryDialog.open()
        }

        contentItem: ListView {
            id: historyList
            clip: true
            spacing: 14
            model: ObdSession.dtcHistory
            ScrollIndicator.vertical: ScrollIndicator {}

            header: Label {
                width: historyList.width
                bottomPadding: 10
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: Theme.muted
                text: qsTr("Every read of this car's codes, also those the app made by itself when the check engine light came on. Distances come from the car's own counter since the codes were cleared when it has one, else from what the app measured while connected.")
            }

            delegate: ColumnLayout {
                id: past

                required property var modelData

                width: historyList.width
                spacing: 2

                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        font.pixelSize: 16
                        font.weight: Font.Medium
                        text: past.modelData.code
                    }
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        font.pixelSize: 12
                        color: Theme.muted
                        text: past.modelData.kinds.map(kind => kind === "stored" ? qsTr("stored")
                                                             : kind === "pending" ? qsTr("pending")
                                                             : kind === "permanent" ? qsTr("permanent") : kind).join(", ")
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: past.modelData.description
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: Theme.muted
                    text: qsTr("First seen %1, last %2, seen %n time(s)", "", past.modelData.times)
                              .arg(past.modelData.first).arg(past.modelData.last)
                }
                Repeater {
                    model: past.modelData.cleared

                    delegate: Label {
                        id: clearRow

                        required property string modelData
                        required property int index

                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        readonly property string back: clearRow.index < past.modelData.cameBack.length
                                                       ? past.modelData.cameBack[clearRow.index] : "-"
                        color: clearRow.back !== "-" ? Theme.warn : Theme.muted
                        text: clearRow.back === "-" ? qsTr("Cleared %1").arg(clearRow.modelData)
                              : clearRow.back === "" ? qsTr("Cleared %1, came back").arg(clearRow.modelData)
                              : qsTr("Cleared %1, came back after %2").arg(clearRow.modelData).arg(clearRow.back)
                    }
                }
            }
        }
    }

    Dialog {
        id: clearHistoryDialog
        Material.background: Theme.card
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 420) // the overlay
        modal: true
        title: qsTr("Clear the code history?")
        footer: ConfirmButtons {}

        contentItem: Label {
            wrapMode: Text.Wrap
            text: qsTr("This car's code history is deleted. The codes in the car stay.")
        }

        onAccepted: ObdSession.clearDtcHistory()
    }
}
