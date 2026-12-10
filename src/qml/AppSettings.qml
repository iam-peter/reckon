pragma Singleton

import QtQuick
import QtCore

// Preferences, kept between sessions.
QtObject {
    id: root

    readonly property Settings calculator: Settings {
        category: "calculator"

        property int angleUnit: 0 // Calculator.Radians
        property int resultFormat: 0 // Calculator.General
        property int precision: -1
        property bool groupDigits: false
        property bool autoCalc: true
        property bool autoComplete: true
        property bool highlight: true
        property bool restoreSession: true
        // Off: reckon goes online only for the ECB's rates.
        property bool currencyRates: false
    }

    readonly property Settings view: Settings {
        category: "view"

        property bool keypad: false
        property bool bitField: false
        property bool sidePanel: true
        property int sideTab: 0
        property int page: 0 // the tab: calculator, graph, script, algebra
        property real sideWidth: 300
    }

    readonly property Settings fonts: Settings {
        category: "fonts"

        property string uiFamily: "Inter"
        property real uiSize: 10
        property string codeFamily: "JetBrains Mono"
        property real codeSize: 11
        property real resultSize: 13
    }

    readonly property Settings graph: Settings {
        category: "graph"

        property var curves: []
        property bool showGrid: true
        property bool showPoints: false
        property bool showTable: false
        property string tableStart: "0"
        property string tableStep: "1"
    }

    readonly property Settings algebra: Settings {
        category: "algebra"

        property string mode: "auto" // "2d", "3d", or auto: 3D for anything in three
        property bool showGrid: true
        property var constructions: [] // point(p), line(p, q), …
        property var hidden: [] // the names of what is not drawn
    }

    readonly property Settings script: Settings {
        category: "script"

        property string current: ""
    }

    readonly property Settings window: Settings {
        category: "window"

        property int width: 900
        property int height: 720
    }
}
