pragma Singleton

import QtQuick

// The app's colours ("graphite"): a neutral dark page, cards a step lighter
// with a hairline border instead of a shadow, one teal accent.
QtObject {
    readonly property color background: "#111315"
    readonly property color card: "#1A1D21"
    readonly property color border: "#2A2E34"
    readonly property color text: "#E6E8EB"
    readonly property color muted: "#8B9098"
    readonly property color accent: "#5EEAD4"
    readonly property color danger: "#5C2B29"
    readonly property int radius: 14
}
