pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import ObdReadr

ApplicationWindow {
    id: window

    width: 420
    height: 860
    visible: true
    title: qsTr("OBD Reader")

    color: Theme.background
    Material.theme: Material.Dark
    Material.accent: Theme.accent
    Material.primary: Theme.background // the tool bars: flat, the page's colour
    Material.background: Theme.background
    Material.foreground: Theme.text

    function leaveDashboard() {
        ObdSession.disconnectAdapter()
        stack.pop(null)
    }

    StackView {
        id: stack
        anchors.fill: parent
        initialItem: ConnectPage {
            onSettingsRequested: stack.push(settingsPage)
            onRecordingsRequested: stack.push(recordingsPage)
            onFuelRequested: stack.push(fuelPage)
            onServiceRequested: stack.push(servicePage)
        }
    }

    Component {
        id: servicePage
        ServicePage {
            onBackRequested: stack.pop()
        }
    }

    Component {
        id: fuelPage
        FuelPage {
            onBackRequested: stack.pop()
        }
    }

    Component {
        id: dashboardPage
        DashboardPage {
            onBackRequested: window.leaveDashboard()
            onLogRequested: stack.push(logPage)
            onDiagnosticsRequested: stack.push(diagnosticsPage)
            onRecordingsRequested: stack.push(recordingsPage)
            onAccelRequested: stack.push(accelPage)
            onSettingsRequested: stack.push(settingsPage)
            onHudRequested: stack.push(hudPage)
        }
    }

    Component {
        id: accelPage
        AccelPage {
            onBackRequested: stack.pop()
        }
    }

    Component {
        id: hudPage
        HudPage {
            onBackRequested: stack.pop()
        }
    }

    Component {
        id: logPage
        LogPage {
            onBackRequested: stack.pop()
        }
    }

    Component {
        id: diagnosticsPage
        DiagnosticsPage {
            onBackRequested: stack.pop()
        }
    }

    Component {
        id: recordingsPage
        RecordingsPage {
            onBackRequested: stack.pop()
            onViewRequested: (path) => stack.push(recordingViewPage, { path: path })
        }
    }

    Component {
        id: settingsPage
        SettingsPage {
            onBackRequested: stack.pop()
            onCustomSensorsRequested: stack.push(customSensorsPage)
            onServiceRequested: stack.push(servicePage)
        }
    }

    Component {
        id: customSensorsPage
        CustomSensorsPage {
            onBackRequested: stack.pop()
        }
    }

    Component {
        id: recordingViewPage
        RecordingViewPage {
            onBackRequested: stack.pop()
        }
    }

    // Open the dashboard as soon as a connection starts; it shows the progress.
    Connections {
        target: ObdSession
        function onStateChanged() {
            if (ObdSession.state === ObdSession.Connecting && stack.depth === 1)
                stack.push(dashboardPage)
        }
        function onAlertRaised(title, text) {
            alertBanner.show(title, text)
        }
        function onDisconnectedFromNotification() {
            stack.pop(null)
        }
    }

    // Alerts while driving, over every page; ✕ or a tap closes it.
    Pane {
        id: alertBanner

        property string title
        property string text

        function show(title, text) {
            alertBanner.title = title
            alertBanner.text = text
            visible = true
            hideTimer.restart()
        }

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 8
        z: 100
        visible: false
        padding: 14
        background: Rectangle {
            color: Theme.danger
            radius: Theme.radius
            border.width: 1
            border.color: Theme.dangerBorder
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 4
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.weight: Font.Medium
                    font.pixelSize: 17
                    color: Theme.dangerTitle
                    text: alertBanner.title
                }
                ToolButton {
                    Layout.topMargin: -8
                    Layout.bottomMargin: -8
                    text: "✕"
                    Material.foreground: Theme.dangerTitle
                    Accessible.name: qsTr("Close")
                    onClicked: alertBanner.visible = false
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.dangerText
                text: alertBanner.text
            }
        }

        TapHandler {
            onTapped: alertBanner.visible = false
        }
        Timer {
            id: hideTimer
            interval: 12000
            onTriggered: alertBanner.visible = false
        }
    }

    // Android's back button.
    onClosing: (close) => {
        if (stack.depth > 2) {
            close.accepted = false
            stack.pop()
        } else if (stack.depth === 2) {
            close.accepted = false
            window.leaveDashboard()
        }
    }
}
