pragma ComponentBehavior: Bound

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts
import ObdReadr

// The saved sensor recordings (CSV): to open, name, sum up (Statistics) or
// export for analysis on a computer.
Page {
    id: page

    signal backRequested()
    signal viewRequested(string path)

    property string message

    Component.onCompleted: ObdSession.refreshRecordings()

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            spacing: 0
            ToolButton {
                text: "‹"
                font.pixelSize: 30
                onClicked: page.backRequested()
            }
            Label {
                Layout.fillWidth: true
                font.weight: Font.Medium
                text: qsTr("Recordings")
            }
        }
    }

    ListView {
        id: list
        anchors.fill: parent
        clip: true
        spacing: 8
        model: ObdSession.recordings
        ScrollIndicator.vertical: ScrollIndicator {}

        header: ColumnLayout {
            width: list.width
            spacing: 0

            Card {
                Layout.fillWidth: true
                Layout.margins: 12
                padding: 14

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 6

                    Switch {
                        Layout.fillWidth: true
                        text: qsTr("Record all sensors")
                        checked: ObdSession.recordAll
                        onToggled: ObdSession.recordAll = checked
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        opacity: 0.7
                        font.pixelSize: 12
                        text: ObdSession.recordAll
                              ? qsTr("Every sensor the car supports is read in the background, each at its own pace: fast-changing ones such as engine speed every second, slow ones such as temperatures every few seconds. Sensors on screen are read more often.")
                              : qsTr("Only the sensors on screen are read and recorded. They update faster this way.")
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                leftPadding: 16
                rightPadding: 16
                bottomPadding: 8
                wrapMode: Text.Wrap
                opacity: 0.7
                font.pixelSize: 12
                text: qsTr("Each connection is saved as a CSV file: a time column, a timestamp column and one column per sensor, one row per reading. Export a file to Downloads or a cloud drive and open it on a computer.")
            }

            Label {
                Layout.fillWidth: true
                leftPadding: 16
                rightPadding: 16
                bottomPadding: 8
                visible: page.message !== ""
                wrapMode: Text.Wrap
                color: Theme.good
                text: page.message
            }

            Label {
                Layout.fillWidth: true
                padding: 16
                visible: list.count === 0
                horizontalAlignment: Text.AlignHCenter
                opacity: 0.7
                text: qsTr("No recordings yet. They start when the app is connected to a car.")
            }
        }

        delegate: Card {
            id: item

            required property var modelData
            required property int index

            x: 12
            width: list.width - 24
            padding: 12

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        // Tap the recording to see it.
                        TapHandler {
                            onTapped: page.viewRequested(item.modelData.path)
                        }

                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.weight: Font.Medium
                            color: Theme.info
                            textFormat: Text.PlainText // the user's own name
                            text: item.modelData.title
                        }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.pixelSize: 12
                            opacity: 0.7
                            text: item.modelData.details
                        }
                        Label {
                            visible: item.modelData.current
                            font.pixelSize: 12
                            color: Theme.bad
                            text: qsTr("● Recording now")
                        }
                    }
                    ToolButton {
                        Layout.alignment: Qt.AlignTop
                        enabled: !item.modelData.current
                        text: "✕"
                        onClicked: {
                            deleteDialog.path = item.modelData.path
                            deleteDialog.name = item.modelData.name
                            deleteDialog.date = item.modelData.date
                            deleteDialog.open()
                        }
                    }
                }

                // In a row of their own: the translated labels are long.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Button {
                        flat: true
                        text: qsTr("Rename")
                        onClicked: nameDialog.edit(item.index, item.modelData)
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Button {
                        flat: true
                        text: qsTr("Statistics")
                        onClicked: {
                            statsDialog.title = item.modelData.title
                            stats.load(item.modelData.path)
                            statsDialog.open()
                        }
                    }
                    Button {
                        flat: true
                        text: qsTr("Export")
                        onClicked: {
                            page.message = ""
                            saveDialog.source = item.modelData.path
                            saveDialog.selectedFile = saveDialog.currentFolder + "/" + item.modelData.exportName
                            saveDialog.open()
                        }
                    }
                }
            }
        }
    }

    RecordingSummary {
        id: stats
    }

    // What can be worked out from a recording alone, without opening it.
    Dialog {
        id: statsDialog
        Material.background: Theme.card

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(page.width - 24, 480)
        // As tall as the list, up to the page; worked out here, since the
        // list fills the dialog and gives it no height of its own.
        height: Math.min(page.height - 48, statsColumn.implicitHeight + topPadding + bottomPadding
                         + implicitHeaderHeight + implicitFooterHeight + 2 * spacing)
        modal: true
        footer: ConfirmButtons {
            showAccept: false
            rejectText: qsTr("Close")
        }

        Flickable {
            id: statsFlick
            anchors.fill: parent
            clip: true
            contentWidth: width
            contentHeight: statsColumn.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollIndicator.vertical: ScrollIndicator {}

            ColumnLayout {
                id: statsColumn
                width: statsFlick.width
                spacing: 8

                BusyIndicator {
                    Layout.alignment: Qt.AlignHCenter
                    visible: stats.loading
                    running: stats.loading
                }
                Label {
                    Layout.fillWidth: true
                    visible: stats.error !== ""
                    wrapMode: Text.Wrap
                    color: Theme.bad
                    text: stats.error
                }
                Repeater {
                    model: stats.summary
                    delegate: RowLayout {
                        id: row
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 12
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            opacity: 0.7
                            text: row.modelData.label
                        }
                        Label {
                            Layout.maximumWidth: statsFlick.width * 0.55
                            horizontalAlignment: Text.AlignRight
                            wrapMode: Text.Wrap
                            font.weight: Font.Medium
                            color: Theme.info
                            text: row.modelData.value
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: saveDialog

        property string source

        title: qsTr("Export recording")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "csv"
        nameFilters: [qsTr("CSV files (*.csv)")]
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted: page.message = ObdSession.exportRecording(source, selectedFile)
    }

    Dialog {
        id: nameDialog
        Material.background: Theme.card

        property int index
        property string path

        function edit(index, recording) {
            nameDialog.index = index
            nameDialog.path = recording.path
            nameField.text = recording.name
            open()
        }

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(page.width - 32, 420)
        modal: true
        title: qsTr("Recording name")
        footer: ConfirmButtons {
            acceptText: qsTr("Save")
        }

        contentItem: ColumnLayout {
            spacing: 4

            TextField {
                id: nameField
                Layout.fillWidth: true
                maximumLength: 60 // recordingnames::kMaxLength
                placeholderText: qsTr("Name, e.g. Tbilisi–Sagarejo")
                onAccepted: nameDialog.accept()
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.7
                font.pixelSize: 12
                text: qsTr("Shown instead of the date, and used in the exported file's name. Leave it empty to have the date back.")
            }
        }

        onOpened: nameField.forceActiveFocus()
        onAccepted: {
            // A word the keyboard still underlines is not in the text yet.
            InputMethod.commit()
            // The list is filled anew, which scrolls it away: bring the
            // recording back to where it was on the screen.
            const before = list.itemAtIndex(index)
            const top = before ? before.y - list.contentY : 0
            ObdSession.renameRecording(path, nameField.text)
            list.positionViewAtIndex(index, ListView.Beginning)
            const after = list.itemAtIndex(index)
            if (after)
                list.contentY = after.y - top
        }
    }

    Dialog {
        id: deleteDialog
        Material.background: Theme.card

        property string path
        property string name
        property string date

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(page.width - 32, 420)
        modal: true
        title: qsTr("Delete this recording?")
        footer: ConfirmButtons {}

        contentItem: ColumnLayout {
            spacing: 8

            Label {
                Layout.fillWidth: true
                visible: deleteDialog.name !== ""
                wrapMode: Text.Wrap
                font.weight: Font.Medium
                textFormat: Text.PlainText
                text: deleteDialog.name
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("The recording from %1 is deleted from the phone. This cannot be undone.").arg(deleteDialog.date)
            }
        }

        onAccepted: ObdSession.deleteRecording(path)
    }
}
