import QtQuick
import QtQuick.Controls
import ObdReadr

// A card: the page's content grouped on a slightly lighter surface with a
// hairline border and rounded corners, no shadow.
Pane {
    padding: 12

    background: Rectangle {
        color: Theme.card
        radius: Theme.radius
        border.width: 1
        border.color: Theme.border
    }
}
