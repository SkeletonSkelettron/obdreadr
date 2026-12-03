pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Tabs in two rows, so that every name shows in full on a narrow phone
// (the Georgian ones are long): the first half on top, the rest below,
// each row filling the width.
Item {
    id: tabs

    property var labels: []
    property int currentIndex: 0
    // A tab was tapped (currentIndex is already set).
    signal activated(int index)

    readonly property int split: Math.ceil(labels.length / 2)

    implicitHeight: rows.implicitHeight

    Rectangle {
        anchors.fill: parent
        color: tabs.Material.backgroundColor
    }

    component Tab: TabButton {
        id: tab

        required property string modelData
        required property int index
        property int offset: 0
        readonly property int tabIndex: index + offset

        Layout.fillWidth: true
        Layout.preferredWidth: 1
        leftPadding: 6
        rightPadding: 6
        checkable: false
        checked: tab.tabIndex === tabs.currentIndex
        text: tab.modelData
        onClicked: {
            tabs.currentIndex = tab.tabIndex
            tabs.activated(tab.tabIndex)
        }

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 2
            visible: tab.checked
            color: tab.Material.accentColor
        }
    }

    ColumnLayout {
        id: rows
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            spacing: 0
            Repeater {
                model: tabs.labels.slice(0, tabs.split)
                delegate: Tab {}
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 0
            Repeater {
                model: tabs.labels.slice(tabs.split)
                delegate: Tab {
                    offset: tabs.split
                }
            }
        }
    }
}
