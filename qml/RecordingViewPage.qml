pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import ObdReadr

// One recording: a summary of the drive and a chart per sensor.
Page {
    id: page

    signal backRequested()

    property string path

    RecordingViewer {
        id: viewer
        path: page.path
    }

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            spacing: 0
            ToolButton {
                text: "‹"
                font.pixelSize: 30
                onClicked: page.backRequested()
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    font.weight: Font.Medium
                    textFormat: Text.PlainText // the user's own name
                    text: viewer.title !== "" ? viewer.title : qsTr("Recording")
                }
                Label {
                    Layout.fillWidth: true
                    visible: viewer.date !== "" && viewer.date !== viewer.title
                    elide: Text.ElideRight
                    font.pixelSize: 12
                    opacity: 0.7
                    text: viewer.date
                }
            }
        }
    }

    ListView {
        id: list
        anchors.fill: parent
        clip: true
        spacing: 10
        topMargin: 12
        bottomMargin: 12
        leftMargin: 12
        rightMargin: 12
        model: viewer.series
        ScrollIndicator.vertical: ScrollIndicator {}

        header: ColumnLayout {
            width: list.width - 24
            spacing: 0

            Label {
                Layout.fillWidth: true
                visible: viewer.error !== ""
                wrapMode: Text.Wrap
                color: Theme.bad
                text: viewer.error
            }

            Card {
                Layout.fillWidth: true
                Layout.bottomMargin: 10
                visible: viewer.loaded
                padding: 14

                GridLayout {
                    anchors.fill: parent
                    columns: 2
                    rowSpacing: 10
                    columnSpacing: 12

                    Repeater {
                        model: viewer.summary
                        delegate: ColumnLayout {
                            id: tile
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.alignment: Qt.AlignBottom // the values in line
                            spacing: 0
                            Label {
                                Layout.fillWidth: true
                                // Whole: "(car)" or "(GPS)" comes at the end.
                                wrapMode: Text.Wrap
                                font.pixelSize: 12
                                opacity: 0.7
                                text: tile.modelData.label
                            }
                            Label {
                                Layout.fillWidth: true
                                fontSizeMode: Text.HorizontalFit
                                minimumPixelSize: 12
                                font.pixelSize: 20
                                font.weight: Font.Medium
                                color: Theme.info
                                text: tile.modelData.value
                            }
                        }
                    }
                }
            }
        }

        delegate: Card {
            id: card

            required property var modelData
            property bool expanded: false

            width: ListView.view.width - 24
            implicitHeight: expanded ? 320 : 180
            padding: 12

            ColumnLayout {
                anchors.fill: parent
                spacing: 4

                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        color: Theme.muted
                        text: card.modelData.name
                    }
                    Label {
                        font.pixelSize: 12
                        color: Theme.muted
                        text: card.modelData.unit
                    }
                }
                LineChart {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    series: card.modelData
                    live: false
                    endTime: viewer.endTime
                    timeSpan: Math.max(5, viewer.endTime - viewer.startTime)
                    lineColor: card.modelData.color
                    textColor: Material.hintTextColor
                    gridColor: Material.dividerColor
                }
            }

            TapHandler {
                onTapped: card.expanded = !card.expanded
            }
        }
    }
}
