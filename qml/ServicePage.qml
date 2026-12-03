pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import ObdReadr

// Service reminders: what is due by distance or time, "done today",
// editing, and the odometer they count from.
Page {
    id: page

    signal backRequested()

    readonly property var colors: ({ due: Theme.bad, soon: Theme.warn, ok: Theme.good, unknown: Theme.unknown })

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
                text: qsTr("Service reminders")
            }
        }
    }

    ListView {
        id: list
        anchors.fill: parent
        clip: true
        spacing: 8
        bottomMargin: 12
        model: ObdSession.serviceItems
        currentIndex: -1 // no jumping to an item when the list changes
        ScrollIndicator.vertical: ScrollIndicator {}
        // The header grows once laid out; start at its top.
        Component.onCompleted: Qt.callLater(list.positionViewAtBeginning)

        header: ColumnLayout {
            width: list.width
            spacing: 8

            Card {
                Layout.fillWidth: true
                Layout.margins: 12
                Layout.bottomMargin: 0
                padding: 14

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 6

                    Label {
                        font.pixelSize: 16
                        font.weight: Font.Medium
                        text: qsTr("Odometer")
                    }
                    Label {
                        font.pixelSize: 26
                        font.weight: Font.Medium
                        font.features: { "tnum": 1 }
                        text: ObdSession.odometer >= 0 ? qsTr("%1 km").arg(Math.round(ObdSession.odometer).toLocaleString(Qt.locale(), "f", 0))
                                                       : qsTr("Not known")
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: Theme.muted
                        text: ObdSession.odometerSource === "car"
                              ? qsTr("From the car's own odometer, plus what the app measured since it last read it.")
                              : qsTr("The car does not report its odometer, so it is the reading you typed plus the distance the app measured since. Drives without the phone are missed: correct it now and then from the dashboard.")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        TextField {
                            id: odometerField
                            Layout.fillWidth: true
                            placeholderText: qsTr("Dashboard reading, km")
                            inputMethodHints: Qt.ImhDigitsOnly
                            validator: IntValidator { bottom: 0; top: 2000000 }
                        }
                        Button {
                            text: qsTr("Set")
                            enabled: odometerField.acceptableInput
                            onClicked: {
                                ObdSession.setOdometer(Number(odometerField.text))
                                odometerField.text = ""
                            }
                        }
                    }
                }
            }

            Button {
                Layout.leftMargin: 12
                highlighted: true
                text: qsTr("Add an item")
                onClicked: editor.edit(-1, { name: "", everyKm: 10000, everyMonths: 12, lastDate: "", lastKm: -1 })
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
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Rectangle {
                        implicitWidth: 12
                        implicitHeight: 12
                        radius: 6
                        color: page.colors[item.modelData.state]
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.weight: Font.Medium
                        text: item.modelData.name
                    }
                }
                Label {
                    Layout.fillWidth: true
                    leftPadding: 22
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: Theme.muted
                    text: [item.modelData.everyKm > 0 ? qsTr("every %1 km").arg(item.modelData.everyKm.toLocaleString(Qt.locale(), "f", 0)) : "",
                           item.modelData.everyMonths > 0 ? qsTr("every %n month(s)", "", item.modelData.everyMonths) : ""]
                          .filter(part => part !== "").join(" · ")
                }
                Label {
                    Layout.fillWidth: true
                    leftPadding: 22
                    wrapMode: Text.Wrap
                    color: page.colors[item.modelData.state]
                    text: item.modelData.next
                }
                Label {
                    Layout.fillWidth: true
                    leftPadding: 22
                    visible: item.modelData.lastText !== ""
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: Theme.muted
                    text: qsTr("Last done: %1").arg(item.modelData.lastText)
                }
                RowLayout {
                    Layout.leftMargin: 14
                    Button {
                        flat: true
                        text: qsTr("Done today")
                        onClicked: ObdSession.serviceDone(item.index)
                    }
                    Button {
                        flat: true
                        text: qsTr("Edit…")
                        onClicked: editor.edit(item.index, item.modelData)
                    }
                }
            }
        }
    }

    Dialog {
        id: editor
        Material.background: Theme.card

        property int index: -1

        function edit(index, entry) {
            editor.index = index
            nameField.text = entry.name
            kmField.text = entry.everyKm > 0 ? String(entry.everyKm) : ""
            monthsField.text = entry.everyMonths > 0 ? String(entry.everyMonths) : ""
            dateField.text = entry.lastDate
            lastKmField.text = entry.lastKm >= 0 ? String(Math.round(entry.lastKm)) : ""
            errorLabel.text = ""
            open()
        }

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 440) // the overlay
        modal: true
        title: editor.index < 0 ? qsTr("New item") : qsTr("Edit item")

        contentItem: ColumnLayout {
            spacing: 4

            TextField {
                id: nameField
                Layout.fillWidth: true
                placeholderText: qsTr("Name, e.g. Timing belt")
            }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: kmField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Every … km")
                    inputMethodHints: Qt.ImhDigitsOnly
                }
                TextField {
                    id: monthsField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Every … months")
                    inputMethodHints: Qt.ImhDigitsOnly
                }
            }
            Label {
                Layout.fillWidth: true
                topPadding: 8
                font.pixelSize: 12
                color: Theme.muted
                text: qsTr("Last done (either or both):")
            }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: dateField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Date, e.g. 2026-12-03")
                    inputMethodHints: Qt.ImhNoPredictiveText
                }
                TextField {
                    id: lastKmField
                    Layout.fillWidth: true
                    placeholderText: qsTr("At km")
                    inputMethodHints: Qt.ImhDigitsOnly
                }
            }
            Label {
                id: errorLabel
                Layout.fillWidth: true
                visible: text !== ""
                wrapMode: Text.Wrap
                color: Theme.bad
            }
        }

        footer: DialogButtonBox {
            Button {
                flat: true
                visible: editor.index >= 0
                text: qsTr("Delete")
                DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole
                onClicked: {
                    ObdSession.removeServiceItem(editor.index)
                    editor.close()
                }
            }
            Button {
                flat: true
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                flat: true
                text: qsTr("Save")
                onClicked: {
                    const error = ObdSession.saveServiceItem(editor.index, {
                        name: nameField.text, everyKm: Number(kmField.text), everyMonths: Number(monthsField.text),
                        lastDate: dateField.text, lastKm: lastKmField.text
                    })
                    if (error === "")
                        editor.close()
                    else
                        errorLabel.text = error
                }
            }
        }
    }
}
