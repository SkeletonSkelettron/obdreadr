pragma Singleton

import QtQuick

// A Palenight-inspired palette with blue-violet surfaces, a lavender accent,
// and distinct colours for status and chart values.
QtObject {
    readonly property color background: "#222533"
    readonly property color card: "#292D3E"
    readonly property color border: "#3E435B"
    readonly property color text: "#C9D0DE"
    readonly property color muted: "#959CBF"
    readonly property color accent: "#C792EA"
    readonly property int radius: 8

    // States.
    readonly property color good: "#C3E88D"
    readonly property color warn: "#FFCB6B"
    readonly property color bad: "#F07178"
    readonly property color info: "#82AAFF"
    readonly property color unknown: "#717CB4"
    // Other highlights.
    readonly property color orange: "#F78C6C"
    readonly property color cyan: "#89DDFF"
    readonly property color purple: "#C792EA"

    // The alert banner and other warnings.
    readonly property color danger: "#4A2638"
    readonly property color dangerBorder: "#8C3F5A"
    readonly property color dangerTitle: "#FFB3C1"
    readonly property color dangerText: "#FFE4EA"
}
