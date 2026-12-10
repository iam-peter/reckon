pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Reckon
import Reckon.Core

// JavaScript against the calculator: a library of scripts kept as files,
// an editor for the current one, and what running it gave: the figure it
// plotted, the MATLAB way, in a graph of its own that each run starts
// afresh, and the output. Curves of expressions can go to the Graph tab
// from there.
ColumnLayout {
    id: pane

    required property Calculator calculator
    required property font monoFont
    property font uiFont: Application.font
    // Empty for the application data folder.
    property string scriptDirectory: ""
    property alias library: library
    property string current: ""
    property alias graph: scriptGraph
    readonly property Figure figure: calculator.script.figure
    // The figure's series, each with its color, the palette's where the
    // script gave none.
    readonly property var entries: figure.entries.map((entry, i) => Object.assign({}, entry, {
        color: entry.color !== "" ? entry.color : String(Theme.curveColor(i)),
        error: scriptGraph.errors[i] ?? "",
    }))
    // The curves of expressions, which the Graph tab can take.
    readonly property var curves: entries.filter(entry => !entry.isData).map(entry => ({
        expression: entry.expression,
        color: entry.color,
        visible: true,
    }))

    // The copy button: these curves should go to the Graph tab.
    signal copyToGraphRequested(var curves)

    spacing: 4

    ScriptLibrary {
        id: library
        directory: pane.scriptDirectory !== "" ? pane.scriptDirectory : library.defaultDirectory
    }

    readonly property string exampleScript: `// Scripts see the calculator as \`calc\`:
//   calc.eval("2 + 2")           evaluates an expression
//   calc.run("x = 5")            evaluates it into the history
//   calc.get("x"), calc.set("x", 1), calc.has("x"), calc.ans
//   calc.define("name", fn)      makes name(...) call fn in expressions
//   calc.format(1 / 3)           formats a number like a result
//   calc.history()               the expressions and results so far
// print(...) writes to the output.
//
// Plotting works as in MATLAB and draws under the script:
//   plot(x, y, "r--o"), fplot("sin(x)", [0, 2 * pi]), linspace(0, 1, 50)
//   hold("on"), title, xlabel, ylabel, legend, grid, axis, xlim, ylim
//   semilogx, semilogy, loglog, and figure() to start over
// Each run starts with an empty figure; the chart button copies its
// curves of expressions to the Graph tab. A script named "startup" runs
// when Reckon starts, a good place for functions used often.

calc.define("cube", x => x * x * x)
calc.define("hyp", (a, b) => Math.sqrt(a * a + b * b))
calc.define("sumsq", (...v) => v.reduce((s, x) => s + x * x, 0))

print("cube(3) =", calc.eval("cube(3)"))
print("hyp(3, 4) =", calc.eval("hyp(3, 4)"))

fplot("cube(x) / 20")
hold("on")
fplot("sin(x) * 4", "--")
const t = linspace(-4, 4, 17)
plot(t, t.map(v => 4 * Math.cos(v)), "o", "DisplayName", "4 cos(t)")
title("Curves and data")
xlabel("x")
ylabel("y")
legend()
`

    function load(name: string) {
        flush()
        current = name
        AppSettings.script.current = name
        if (shown) {
            editor.text = name !== "" ? library.read(name) : ""
            editor.modified = false
        }
    }

    // Writes the editor's text to its file, if it changed.
    function flush() {
        if (current !== "" && shown && editor.modified) {
            library.write(current, editor.text)
            editor.modified = false
        }
    }

    function run() {
        flush()
        pane.calculator.script.run(shown ? editor.text : library.read(current), current)
    }

    // Names from the side panel go where the cursor is.
    function insert(text: string) {
        if (editor.readOnly)
            return
        editor.remove(editor.selectionStart, editor.selectionEnd)
        editor.insert(editor.cursorPosition, text)
        editor.forceActiveFocus()
    }

    function focusEditor() {
        editor.forceActiveFocus()
    }

    function create() {
        const name = library.create(qsTr("Untitled"))
        if (name !== "")
            load(name)
        editor.forceActiveFocus()
    }

    function remove() {
        if (current === "")
            return
        library.remove(current)
        editor.modified = false
        current = ""
        load(library.names[0] ?? "")
    }

    // The script goes into the editor the first time the pane is on
    // screen: a TextArea that has never been shown drops text it is given
    // while hidden. Until then the current script is run from its file.
    property bool shown: false

    function show() {
        if (shown || !visible)
            return
        shown = true
        editor.text = current !== "" ? library.read(current) : ""
        editor.modified = false
    }

    onVisibleChanged: show()
    Component.onCompleted: {
        if (library.names.length === 0) {
            library.write(qsTr("Example"), exampleScript)
            load(qsTr("Example"))
        } else {
            const remembered = AppSettings.script.current
            load(library.names.includes(remembered) ? remembered : library.names[0])
        }
        // Once the layout has decided which page is on screen.
        Qt.callLater(show)
    }

    Connections {
        target: library
        function onNamesChanged() {
            if (!library.names.includes(pane.current))
                pane.load(library.names[0] ?? "")
        }
    }

    Timer {
        id: autosave
        interval: 800
        onTriggered: pane.flush()
    }

    PanelHeader {
        Layout.fillWidth: true
        title: qsTr("Script")
        IconButton { iconName: "plus"; tip: qsTr("New script"); onClicked: pane.create() }
        IconButton {
            iconName: "play"
            tip: qsTr("Run (Ctrl+Enter)")
            enabled: pane.current !== ""
            onClicked: pane.run()
        }
        IconButton {
            iconName: "pencil"
            tip: qsTr("Rename")
            enabled: pane.current !== ""
            onClicked: {
                renameField.text = pane.current
                renameDialog.open()
            }
        }
        IconButton {
            iconName: "trash-2"
            tip: qsTr("Delete")
            enabled: pane.current !== ""
            onClicked: deleteDialog.open()
        }
    }

    ComboBox {
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 6
        model: library.names
        currentIndex: library.names.indexOf(pane.current)
        onActivated: index => pane.load(library.names[index])
    }

    SplitView {
        Layout.fillWidth: true
        Layout.fillHeight: true
        orientation: Qt.Vertical
        handle: SplitterHandle {}

        Flickable {
            SplitView.fillHeight: true
            SplitView.minimumHeight: 80
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            ScrollBar.horizontal: ScrollBar {}

            TextArea.flickable: TextArea {
                id: editor
                objectName: "scriptEditor"

                property bool modified: false

                font: pane.monoFont
                placeholderText: pane.current === "" ? qsTr("Add a script with +") : qsTr("// JavaScript")
                readOnly: pane.current === ""
                wrapMode: TextEdit.NoWrap
                selectByMouse: true
                tabStopDistance: 4 * fontMetrics.averageCharacterWidth
                onTextChanged: {
                    modified = true
                    autosave.restart()
                }
                Keys.onPressed: event => {
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                            && event.modifiers & Qt.ControlModifier) {
                        pane.run()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Tab) {
                        editor.insert(editor.cursorPosition, "    ")
                        event.accepted = true
                    }
                }

                FontMetrics {
                    id: fontMetrics
                    font: pane.monoFont
                }
            }
        }

        // Only there when the run plotted.
        ColumnLayout {
            id: graphSection
            visible: pane.figure.count > 0
            SplitView.preferredHeight: 260
            SplitView.minimumHeight: 120
            spacing: 2

            PanelHeader {
                Layout.fillWidth: true
                title: qsTr("Graph")
                IconButton { iconName: "zoom-in"; tip: qsTr("Zoom in"); onClicked: scriptGraph.zoomIn() }
                IconButton { iconName: "zoom-out"; tip: qsTr("Zoom out"); onClicked: scriptGraph.zoomOut() }
                IconButton { iconName: "maximize"; tip: qsTr("Standard view"); onClicked: scriptGraph.resetView() }
                IconButton {
                    objectName: "copyToGraph"
                    iconName: "chart-line"
                    tip: qsTr("Copy the curves of expressions to the Graph tab")
                    enabled: pane.curves.length > 0
                    onClicked: pane.copyToGraphRequested(pane.curves)
                }
            }

            Label {
                objectName: "figureTitle"
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                visible: text !== ""
                text: pane.figure.title
                font.pointSize: pane.uiFont.pointSize + 1
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }

            // Which line is which series, once the script asked for a
            // legend; what is wrong with a curve shows anyway. calc.plot's
            // curves have their expressions shown, as they always had.
            Flow {
                objectName: "figureLegend"
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                spacing: 12

                Repeater {
                    model: pane.entries
                    delegate: Row {
                        id: legendItem
                        required property var modelData
                        visible: modelData.error !== ""
                                 || (pane.figure.legend ? modelData.inLegend : !pane.figure.fitted)
                        spacing: 5
                        SeriesSwatch {
                            anchors.verticalCenter: parent.verticalCenter
                            color: legendItem.modelData.color
                            lineStyle: legendItem.modelData.lineStyle
                            lineWidth: legendItem.modelData.lineWidth
                            marker: legendItem.modelData.marker
                            markerSize: legendItem.modelData.markerSize
                            markerEdge: legendItem.modelData.markerEdge
                            markerFace: legendItem.modelData.markerFace
                            background: Theme.graphBackground
                            fallback: Theme.graphAxis
                        }
                        Label {
                            text: legendItem.modelData.error !== ""
                                  ? `${legendItem.modelData.label}: ${legendItem.modelData.error}`
                                  : legendItem.modelData.label
                            font: legendItem.modelData.isData ? pane.uiFont : pane.monoFont
                            color: legendItem.modelData.error !== "" ? Theme.error : Theme.expression
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 2

                // The y label, read upwards.
                Item {
                    visible: pane.figure.yLabel !== ""
                    Layout.fillHeight: true
                    implicitWidth: yLabel.implicitHeight + 4
                    Label {
                        id: yLabel
                        objectName: "figureYLabel"
                        anchors.centerIn: parent
                        rotation: -90
                        text: pane.figure.yLabel
                        color: Theme.graphAxis
                    }
                }

                GraphView {
                    id: scriptGraph
                    objectName: "scriptGraph"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    calculator: pane.calculator
                    figure: pane.figure
                    seriesColors: Theme.curves
                    showGrid: pane.figure.grid < 0 ? AppSettings.graph.showGrid : pane.figure.grid === 1
                    backgroundColor: Theme.graphBackground
                    gridColor: Theme.graphGrid
                    axisColor: Theme.graphAxis
                    textColor: Theme.graphAxis
                    font: pane.uiFont
                }
            }

            Label {
                objectName: "figureXLabel"
                Layout.fillWidth: true
                visible: text !== ""
                text: pane.figure.xLabel
                color: Theme.graphAxis
                horizontalAlignment: Text.AlignHCenter
            }
        }

        ColumnLayout {
            SplitView.preferredHeight: 140
            SplitView.minimumHeight: 40
            spacing: 0

            PanelHeader {
                Layout.fillWidth: true
                title: qsTr("Output")
                IconButton {
                    iconName: "x"
                    tip: qsTr("Clear the output")
                    onClicked: pane.calculator.script.clearOutput()
                }
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true

                TextArea {
                    id: output
                    objectName: "scriptOutput"
                    readOnly: true
                    font: pane.monoFont
                    text: pane.calculator.script.output
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    onTextChanged: cursorPosition = length
                }
            }
        }
    }

    ModalDialog {
        id: renameDialog
        title: qsTr("Rename the script")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: renameField.forceActiveFocus()
        onAccepted: {
            const name = renameField.text.trim()
            if (name !== "" && name !== pane.current && library.rename(pane.current, name)) {
                pane.current = name
                AppSettings.script.current = name
            }
        }
        contentItem: TextField {
            id: renameField
            onAccepted: renameDialog.accept()
        }
    }

    ModalDialog {
        id: deleteDialog
        title: qsTr("Delete the script")
        standardButtons: Dialog.Yes | Dialog.No
        onAccepted: pane.remove()
        contentItem: Label {
            wrapMode: Text.Wrap
            text: qsTr("Delete “%1”? This cannot be undone.").arg(pane.current)
        }
    }
}
