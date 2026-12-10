pragma Singleton

import QtQuick
import IgittStyle as Styles

// Reckon's colors, by what they are for, from the roles of the theme in
// use (see docs/THEMES.md), so that every theme colors the display, the
// editor and the graphs as it colors the controls.
QtObject {
    id: theme

    readonly property var roles: Styles.TokenInterface.semantics
    readonly property bool dark: Styles.TokenInterface.dark

    // The display: what was typed, what came of it, and what went wrong.
    readonly property color expression: roles.text_muted
    readonly property color result: roles.text_default
    readonly property color error: roles.danger_default
    readonly property color separator: roles.stroke_subtle
    readonly property color preview: roles.text_muted

    // Syntax colors of the editor: numbers and text, functions,
    // variables, and operators with the block words.
    readonly property color number: roles.syntax_number
    readonly property color text: roles.syntax_string
    readonly property color functionColor: roles.syntax_function
    readonly property color variable: roles.syntax_preprocessor
    readonly property color operator: roles.syntax_comment

    // The graph: its paper, its grid and axes, and the curves one after
    // the other in the colors of the theme's lanes.
    readonly property color graphBackground: roles.background_elevated
    readonly property color graphGrid: roles.stroke_subtle
    readonly property color graphAxis: roles.text_muted
    readonly property list<color> curves: roles.graph_lanes

    function curveColor(index: int): color {
        return curves[index % curves.length]
    }
}
