pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import ObdReadr

// The car: the make, model and year the user gives (for fault codes and web
// searches), what its VIN tells, and what it reports about itself over OBD:
// the standard it was built to, distances, its control units and their
// software (calibration) versions.
Item {
    id: page

    readonly property bool running: ObdSession.state === ObdSession.Running
    readonly property var vin: ObdSession.vinInfo
    readonly property var info: ObdSession.carInfo
    readonly property bool busy: page.info.busy === true
    readonly property bool answered: (page.info.standard ?? "") !== "" || (page.info.fuelType ?? "") !== ""
                                     || (page.info.values ?? []).length > 0 || (page.info.ecus ?? []).length > 0
                                     || (page.info.calibrations ?? []).length > 0

    // Read once the tab is first shown while connected.
    function readOnce() {
        if (page.visible && page.running && page.info.read !== true && !page.busy)
            ObdSession.readCarInfo()
    }

    onVisibleChanged: page.readOnce()
    onRunningChanged: page.readOnce()

    component Section: Card {
        Layout.fillWidth: true
        padding: 14
    }

    component Title: Label {
        font.pixelSize: 16
        font.weight: Font.Medium
    }

    component Hint: Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        font.pixelSize: 12
        opacity: 0.65
    }

    component InfoRow: RowLayout {
        id: infoRow
        required property string name
        required property string value
        Layout.fillWidth: true
        visible: infoRow.value !== ""
        spacing: 12
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.muted
            text: infoRow.name
        }
        Label {
            Layout.maximumWidth: infoRow.width * 0.6
            horizontalAlignment: Text.AlignRight
            wrapMode: Text.Wrap
            font.weight: Font.Medium
            font.features: { "tnum": 1 }
            text: infoRow.value
        }
    }

    component ItemList: ColumnLayout {
        id: itemList
        required property string title
        required property var items
        Layout.fillWidth: true
        Layout.topMargin: 6
        visible: itemList.items.length > 0
        spacing: 2
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.muted
            text: itemList.title
        }
        Repeater {
            model: itemList.items
            delegate: Label {
                required property string modelData
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                font.family: "monospace"
                text: modelData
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

            // The car as the user names it -----------------------------------
            Section {
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 4

                    Title {
                        text: qsTr("This car")
                    }
                    TextField {
                        Layout.fillWidth: true
                        placeholderText: (page.vin.make ?? "") !== ""
                                         ? qsTr("Make (from the VIN: %1)").arg(page.vin.make)
                                         : qsTr("Make, e.g. Toyota")
                        text: ObdSession.carMake
                        inputMethodHints: Qt.ImhNoPredictiveText
                        onEditingFinished: ObdSession.carMake = text
                    }
                    TextField {
                        Layout.fillWidth: true
                        placeholderText: qsTr("Model, e.g. Corolla")
                        text: ObdSession.carModel
                        inputMethodHints: Qt.ImhNoPredictiveText
                        onEditingFinished: ObdSession.carModel = text
                    }
                    TextField {
                        Layout.fillWidth: true
                        placeholderText: (page.vin.year ?? 0) > 0
                                         ? qsTr("Year (from the VIN: %1)").arg(page.vin.year)
                                         : qsTr("Year, e.g. 2015")
                        text: ObdSession.carYear > 0 ? String(ObdSession.carYear) : ""
                        inputMethodHints: Qt.ImhDigitsOnly
                        validator: IntValidator { bottom: 0; top: 2100 }
                        onEditingFinished: ObdSession.carYear = parseInt(text) || 0
                    }
                    Hint {
                        text: qsTr("Codes starting P1, B1, C1 or U1 mean different things on each make, so they are looked up for this one; a web search for a code adds the model and year. The car does not report its model or engine over OBD. Left empty, the make and year come from the VIN.")
                    }
                }
            }

            // What the VIN tells ---------------------------------------------
            Section {
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 6

                    Title {
                        text: qsTr("VIN")
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        wrapMode: Text.WrapAnywhere
                        font.family: "monospace"
                        font.pixelSize: 18
                        text: page.vin.vin ?? ""
                    }
                    InfoRow {
                        name: qsTr("Make")
                        value: page.vin.make ?? ""
                    }
                    InfoRow {
                        name: qsTr("Built in")
                        value: page.vin.country ?? ""
                    }
                    InfoRow {
                        name: qsTr("Model year")
                        value: (page.vin.year ?? 0) > 0 ? String(page.vin.year) : ""
                    }
                    Hint {
                        text: (page.vin.vin ?? "") === ""
                              ? (page.running ? qsTr("The car did not report its VIN; many cars from before 2005 do not.")
                                              : qsTr("Connect to the car to read its VIN."))
                              : ObdSession.vin === "" ? qsTr("Read on an earlier connection.")
                              : qsTr("The model year is the VIN's 10th character, which most makers use for it; check it against the car's papers.")
                    }
                }
            }

            // What the car reports ------------------------------------------
            Section {
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 6

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Title {
                            Layout.fillWidth: true
                            text: qsTr("From the car")
                        }
                        BusyIndicator {
                            implicitWidth: 32
                            implicitHeight: 32
                            running: page.busy
                            visible: running
                        }
                        Button {
                            flat: true
                            text: page.info.read === true ? qsTr("Read again") : qsTr("Read")
                            enabled: page.running && !page.busy
                            onClicked: ObdSession.readCarInfo()
                        }
                    }
                    InfoRow {
                        name: qsTr("OBD standard")
                        value: page.info.standard ?? ""
                    }
                    InfoRow {
                        name: qsTr("Fuel")
                        value: page.info.fuelType ?? ""
                    }
                    Repeater {
                        model: page.info.values ?? []
                        delegate: InfoRow {
                            required property var modelData
                            name: modelData.name
                            value: modelData.value
                        }
                    }
                    ItemList {
                        title: qsTr("Control units")
                        items: page.info.ecus ?? []
                    }
                    ItemList {
                        title: qsTr("Calibration IDs (software versions)")
                        items: page.info.calibrations ?? []
                    }
                    ItemList {
                        title: qsTr("Calibration verification numbers")
                        items: page.info.cvns ?? []
                    }
                    Hint {
                        text: !page.running && !page.answered ? qsTr("Connect to the car to read what it reports about itself.")
                              : page.info.read === true && !page.answered ? qsTr("The car did not answer these questions.")
                              : qsTr("Distances and times count from when the fault codes were last cleared. A calibration ID changes when a control unit's software is updated or tuned.")
                    }
                }
            }
        }
    }
}
