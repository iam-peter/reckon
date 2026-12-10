pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Reckon
import Reckon.Core

// Curves over the calculator's variables and functions: y = f(x),
// parametric x(t), y(t), polar r = f(θ) and implicit equations in x and
// y. A list of expressions, each in its color, and the plot under it.
ColumnLayout {
    id: pane

    required property Calculator calculator
    required property font monoFont
    property font uiFont: Application.font
    property alias graph: graph
    // The curve field typed in last, where names from the side panel go.
    property TextField activeField: null

    spacing: 4

    // Into the curve typed in last, or a new curve when there is none.
    function insert(text: string) {
        if (!activeField) {
            addCurve(text, "")
            return
        }
        activeField.remove(activeField.selectionStart, activeField.selectionEnd)
        activeField.insert(activeField.cursorPosition, text)
        activeField.forceActiveFocus()
    }

    ListModel {
        id: curves
    }

    // Every change goes to the settings and the plot.
    function store() {
        const list = []
        for (let i = 0; i < curves.count; ++i) {
            const curve = curves.get(i)
            list.push({expression: curve.expression, color: String(curve.color), visible: curve.visible,
                       from: curve.from, to: curve.to})
        }
        AppSettings.graph.curves = list
        graph.curves = list
        pane.calculator.setCurveExpressions(list.map(curve => curve.expression))
        refreshSliders()
    }

    // A slider for each plain number the curves read, a = 2, which sets
    // it, and plays it back and forth.
    ListModel {
        id: sliderModel
    }

    // 5, 10, 20, 50, …: the range a slider for `value` starts with.
    function sliderSpan(value: real): real {
        const wanted = Math.max(5, 2 * Math.abs(value))
        for (let decade = 1; ; decade *= 10) {
            for (const step of [1, 2, 5]) {
                if (step * decade >= wanted)
                    return step * decade
            }
        }
    }

    function refreshSliders() {
        const expressions = []
        for (let i = 0; i < curves.count; ++i) {
            if (curves.get(i).visible)
                expressions.push(curves.get(i).expression)
        }
        const found = pane.calculator.sliders(expressions)
        for (let i = sliderModel.count - 1; i >= 0; --i) {
            if (!found.some(s => s.name === sliderModel.get(i).name))
                sliderModel.remove(i)
        }
        for (const slider of found) {
            let index = -1
            for (let i = 0; i < sliderModel.count; ++i) {
                if (sliderModel.get(i).name === slider.name)
                    index = i
            }
            if (index >= 0) {
                sliderModel.setProperty(index, "value", slider.value)
                continue
            }
            const span = sliderSpan(slider.value)
            let at = 0
            while (at < sliderModel.count && sliderModel.get(at).name < slider.name)
                ++at
            sliderModel.insert(at, {name: slider.name, value: slider.value, from: -span, to: span,
                                    playing: false, direction: 1})
        }
    }

    // The value rounded to the slider's steps, so the history reads 2.35
    // rather than 2.3471.
    function setSlider(index: int, value: real) {
        const slider = sliderModel.get(index)
        const step = (slider.to - slider.from) / 200
        const decimals = Math.max(0, Math.ceil(-Math.log10(step)))
        const text = String(Number(value.toFixed(decimals)))
        sliderModel.setProperty(index, "value", Number(text))
        pane.calculator.setVariable(slider.name, text)
    }

    Connections {
        target: pane.calculator
        function onEvaluated() { pane.refreshSliders() }
    }

    // Back and forth in four seconds, for each slider playing.
    Timer {
        id: animation
        interval: 40
        repeat: true
        running: {
            for (let i = 0; i < sliderModel.count; ++i) {
                if (sliderModel.get(i).playing)
                    return pane.visible
            }
            return false
        }
        onTriggered: {
            for (let i = 0; i < sliderModel.count; ++i) {
                const slider = sliderModel.get(i)
                if (!slider.playing)
                    continue
                let direction = slider.direction
                let value = slider.value + direction * (slider.to - slider.from) / 100
                if (value >= slider.to || value <= slider.from) {
                    value = Math.max(slider.from, Math.min(slider.to, value))
                    direction = -direction
                }
                sliderModel.setProperty(i, "direction", direction)
                pane.setSlider(i, value)
            }
        }
    }

    // A variable a curve used went: the curve says its last value instead.
    Connections {
        target: pane.calculator
        function onVariableRemoved(name: string, value: string) {
            let changed = false
            for (let i = 0; i < curves.count; ++i) {
                const expression = curves.get(i).expression
                const replaced = pane.calculator.replaceInCurve(expression, name, value)
                if (replaced !== expression) {
                    curves.setProperty(i, "expression", replaced)
                    changed = true
                }
            }
            if (changed)
                pane.store()
        }
        // A variable a curve used has another name.
        function onVariableRenamed(from: string, to: string) {
            let changed = false
            for (let i = 0; i < curves.count; ++i) {
                const expression = curves.get(i).expression
                const renamed = pane.calculator.renameInCurve(expression, from, to)
                if (renamed !== expression) {
                    curves.setProperty(i, "expression", renamed)
                    changed = true
                }
            }
            if (changed)
                pane.store()
        }
    }

    function addCurve(expression: string, color: string) {
        curves.append({
            expression: expression,
            color: color !== "" ? color : String(Theme.curveColor(curves.count)),
            visible: true,
            from: "",
            to: "",
        })
        store()
    }

    function clear() {
        curves.clear()
        store()
    }

    function setColor(index: int, color: string) {
        curves.setProperty(index, "color", color)
        store()
    }

    Component.onCompleted: {
        const stored = AppSettings.graph.curves
        if (stored && stored.length > 0) {
            for (const curve of stored)
                curves.append({expression: curve.expression, color: curve.color, visible: curve.visible !== false,
                               from: curve.from ?? "", to: curve.to ?? ""})
        } else {
            curves.append({expression: "sin(x)", color: String(Theme.curveColor(0)), visible: true, from: "", to: ""})
        }
        store()
    }

    PanelHeader {
        Layout.fillWidth: true
        title: qsTr("Graph")
        IconButton { iconName: "plus"; tip: qsTr("Add a curve"); onClicked: pane.addCurve("", "") }
        IconButton { iconName: "zoom-in"; tip: qsTr("Zoom in"); onClicked: graph.zoomIn() }
        IconButton { iconName: "zoom-out"; tip: qsTr("Zoom out"); onClicked: graph.zoomOut() }
        IconButton { iconName: "maximize"; tip: qsTr("Standard view"); onClicked: graph.resetView() }
        IconButton {
            iconName: "hash"
            tip: qsTr("Grid")
            checkable: true
            checked: AppSettings.graph.showGrid
            onToggled: AppSettings.graph.showGrid = checked
        }
        IconButton {
            objectName: "pointsButton"
            iconName: "crosshair"
            tip: qsTr("Zeros, extremes and intersections")
            checkable: true
            checked: AppSettings.graph.showPoints
            onToggled: AppSettings.graph.showPoints = checked
        }
        IconButton {
            iconName: "table"
            tip: qsTr("Table of values")
            checkable: true
            checked: AppSettings.graph.showTable
            onToggled: AppSettings.graph.showTable = checked
        }
        IconButton {
            iconName: "copy"
            tip: qsTr("Copy the graph as an image")
            onClicked: graph.grabToImage(result => Clipboard.setImage(result.image))
        }
        IconButton { iconName: "download"; tip: qsTr("Save the graph as an image…"); onClicked: saveDialog.open() }
    }

    ListView {
        id: curveList

        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(contentHeight, 160)
        model: curves
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        delegate: Item {
            id: row

            required property int index
            required property string expression
            required property string color
            required property var model

            readonly property string error: graph.errors[index] ?? ""
            readonly property string shape: graph.shapes[index] ?? "function"
            // Of a parametric or polar curve: what it is drawn over.
            readonly property bool ranged: shape === "parametric" || shape === "polar"

            width: ListView.view.width
            implicitHeight: rowLayout.implicitHeight + (error !== "" ? errorLabel.implicitHeight + 2 : 0) + 4
            height: implicitHeight

            RowLayout {
                id: rowLayout
                x: 6
                width: parent.width - 12
                spacing: 6

                Rectangle {
                    width: 16
                    height: 16
                    radius: 8
                    color: row.color
                    border.color: Qt.darker(row.color, 1.3)
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            colorDialog.index = row.index
                            colorDialog.selectedColor = row.color
                            colorDialog.open()
                        }
                    }
                }
                Label {
                    // An equation says what it is itself.
                    text: row.shape === "parametric" ? "(x, y) =" : "y ="
                    visible: row.shape === "parametric"
                             || (row.shape === "function" && !/^\s*y\s*=/.test(row.expression))
                    font: pane.monoFont
                    color: Theme.expression
                }
                TextField {
                    id: field
                    Layout.fillWidth: true
                    text: row.expression
                    font: pane.monoFont
                    placeholderText: qsTr("sin(x), cos(t), sin(t), r = 1 + cos(θ) or x^2 + y^2 = 4")
                    onActiveFocusChanged: {
                        if (activeFocus)
                            pane.activeField = field
                    }
                    onEditingFinished: {
                        if (text !== row.expression) {
                            curves.setProperty(row.index, "expression", text)
                            pane.store()
                        }
                    }
                    Keys.onReturnPressed: field.focus = false
                }
                Label {
                    visible: row.ranged
                    text: row.shape === "polar" ? "θ" : "t"
                    font: pane.monoFont
                    color: Theme.expression
                }
                TextField {
                    id: fromField
                    Layout.preferredWidth: 56
                    visible: row.ranged
                    text: row.model.from
                    placeholderText: "0"
                    font: pane.monoFont
                    horizontalAlignment: TextInput.AlignRight
                    onEditingFinished: {
                        if (text !== row.model.from) {
                            curves.setProperty(row.index, "from", text)
                            pane.store()
                        }
                    }
                    Keys.onReturnPressed: fromField.focus = false
                }
                Label { visible: row.ranged; text: qsTr("to") }
                TextField {
                    id: toField
                    Layout.preferredWidth: 56
                    visible: row.ranged
                    text: row.model.to
                    placeholderText: "2pi"
                    font: pane.monoFont
                    horizontalAlignment: TextInput.AlignRight
                    onEditingFinished: {
                        if (text !== row.model.to) {
                            curves.setProperty(row.index, "to", text)
                            pane.store()
                        }
                    }
                    Keys.onReturnPressed: toField.focus = false
                }
                IconButton {
                    iconName: row.model.visible ? "eye" : "eye-off"
                    tip: row.model.visible ? qsTr("Hide") : qsTr("Show")
                    onClicked: {
                        curves.setProperty(row.index, "visible", !row.model.visible)
                        pane.store()
                    }
                }
                IconButton {
                    iconName: "x"
                    tip: qsTr("Remove")
                    onClicked: {
                        curves.remove(row.index)
                        pane.store()
                    }
                }
            }
            Label {
                id: errorLabel
                anchors.top: rowLayout.bottom
                anchors.topMargin: 2
                x: 52
                width: parent.width - 60
                text: row.error
                visible: row.error !== ""
                color: Theme.error
                font.pointSize: pane.uiFont.pointSize - 1
                elide: Text.ElideRight
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 0

        GraphView {
            id: graph

            Layout.fillWidth: true
            Layout.fillHeight: true
            calculator: pane.calculator
            showGrid: AppSettings.graph.showGrid
            showPoints: AppSettings.graph.showPoints
            backgroundColor: Theme.graphBackground
            gridColor: Theme.graphGrid
            axisColor: Theme.graphAxis
            textColor: Theme.graphAxis
            font: pane.uiFont
        }

        // x, t or θ and the curves' values at it, from a start in steps.
        ColumnLayout {
            id: valueTable

            readonly property int columnWidth: 104
            // Never more than 40% of the pane: the graph comes first, and
            // more columns scroll sideways. At least enough for the start
            // and the step to show, pi/8 say, in the style's padded fields.
            readonly property int panelWidth: Math.max(Math.min(columnWidth * (columns.length + 1) + 16, 420,
                                                                pane.width * 0.4), 264)
            readonly property var table: {
                graph.revision
                return AppSettings.graph.showTable
                        ? graph.table(AppSettings.graph.tableStart, AppSettings.graph.tableStep, rowCount)
                        : ({})
            }
            readonly property var columns: table.columns ?? []
            readonly property var titles: table.titles ?? []
            readonly property string parameter: table.parameter ?? "x"
            readonly property int rowCount: 101
            // Why saving it did not work.
            property string saveError

            objectName: "valueTable"
            visible: AppSettings.graph.showTable
            Layout.fillHeight: true
            Layout.preferredWidth: panelWidth
            Layout.minimumWidth: panelWidth
            Layout.maximumWidth: panelWidth
            Layout.leftMargin: 4
            Layout.rightMargin: 4
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                // x, t or θ: the first column says which.
                Label { text: qsTr("From") }
                TextField {
                    id: tableStart
                    Layout.fillWidth: true
                    Layout.minimumWidth: 30
                    Layout.preferredWidth: 50
                    text: AppSettings.graph.tableStart
                    font: pane.monoFont
                    onEditingFinished: AppSettings.graph.tableStart = text
                    Keys.onReturnPressed: tableStart.focus = false
                }
                Label { text: qsTr("step") }
                TextField {
                    id: tableStep
                    Layout.fillWidth: true
                    Layout.minimumWidth: 30
                    Layout.preferredWidth: 50
                    text: AppSettings.graph.tableStep
                    font: pane.monoFont
                    onEditingFinished: AppSettings.graph.tableStep = text
                    Keys.onReturnPressed: tableStep.focus = false
                }
                IconButton {
                    objectName: "copyTable"
                    iconName: "copy"
                    tip: qsTr("Copy the table, to paste into a spreadsheet")
                    enabled: valueTable.columns.length > 0
                    onClicked: Clipboard.setText(graph.tableText(AppSettings.graph.tableStart,
                                                                 AppSettings.graph.tableStep,
                                                                 valueTable.rowCount, "\t"))
                }
                IconButton {
                    iconName: "download"
                    tip: qsTr("Save the table as CSV")
                    enabled: valueTable.columns.length > 0
                    onClicked: tableDialog.open()
                }
            }
            Label {
                Layout.fillWidth: true
                text: (valueTable.table.error ?? "") || valueTable.saveError
                visible: text !== ""
                color: Theme.error
                wrapMode: Text.Wrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("The curves that are shown have their values here.")
                visible: valueTable.columns.length === 0 && (valueTable.table.error ?? "") === ""
                color: Theme.preview
                wrapMode: Text.Wrap
            }
            // The header and the rows, which go sideways together when
            // there are more columns than fit.
            Flickable {
                id: tableArea
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.leftMargin: 4
                clip: true
                contentWidth: valueTable.columnWidth * (valueTable.columns.length + 1)
                contentHeight: height
                flickableDirection: Flickable.HorizontalFlick
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.horizontal: ScrollBar {}

            // The curves' colors over their columns.
            Row {
                id: tableHead
                Label {
                    width: valueTable.columnWidth
                    text: valueTable.parameter
                    font: pane.monoFont
                    elide: Text.ElideLeft
                    horizontalAlignment: Text.AlignRight
                }
                Repeater {
                    model: valueTable.columns
                    delegate: Item {
                        id: head
                        required property int modelData
                        required property int index
                        width: valueTable.columnWidth
                        height: 16
                        // What the column holds: y = …, x = … of x(t), r = ….
                        Label {
                            anchors.right: dotOf.left
                            anchors.rightMargin: 4
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            text: valueTable.titles[head.index] ?? ""
                            font.pointSize: Math.max(pane.uiFont.pointSize - 1, 7)
                            color: Theme.preview
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignRight
                        }
                        HoverHandler { id: headHover }
                        ToolTip.text: valueTable.titles[head.index] ?? ""
                        ToolTip.visible: headHover.hovered
                        ToolTip.delay: 400
                        Rectangle {
                            id: dotOf
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            width: 12
                            height: 12
                            radius: 6
                            color: curves.count > head.modelData ? curves.get(head.modelData).color : "transparent"
                        }
                    }
                }
            }
            ListView {
                id: tableRows
                y: tableHead.height
                width: tableArea.contentWidth
                height: tableArea.height - tableHead.height
                clip: true
                model: valueTable.table.rows ?? []
                boundsBehavior: Flickable.StopAtBounds
                // At the right of what shows, not of all the columns.
                ScrollBar.vertical: ScrollBar {
                    parent: tableArea
                    x: tableArea.width - width
                    y: tableRows.y
                    height: tableRows.height
                }
                delegate: Row {
                    id: tableRow
                    required property var modelData
                    required property int index
                    Repeater {
                        model: tableRow.modelData
                        delegate: Label {
                            required property string modelData
                            required property int index
                            width: valueTable.columnWidth
                            text: modelData
                            font: pane.monoFont
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignRight
                            color: index === 0 ? Theme.expression : Theme.result
                        }
                    }
                }
            }
            }
        }
    }

    // The sliders, under the plot.
    ColumnLayout {
        objectName: "sliderPanel"
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 6
        visible: sliderModel.count > 0
        spacing: 0

        Repeater {
            model: sliderModel
            delegate: RowLayout {
                id: sliderRow
                required property int index
                required property string name
                required property real value
                required property real from
                required property real to
                required property bool playing
                Layout.fillWidth: true
                spacing: 6

                IconButton {
                    objectName: "play_" + sliderRow.name
                    iconName: sliderRow.playing ? "pause" : "play"
                    tip: sliderRow.playing ? qsTr("Stop %1").arg(sliderRow.name) : qsTr("Play %1").arg(sliderRow.name)
                    onClicked: sliderModel.setProperty(sliderRow.index, "playing", !sliderRow.playing)
                }
                Label {
                    text: sliderRow.name
                    font: pane.monoFont
                    Layout.minimumWidth: 24
                }
                TextField {
                    Layout.preferredWidth: 56
                    text: String(sliderRow.from)
                    font: pane.monoFont
                    horizontalAlignment: TextInput.AlignRight
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Lowest value")
                    onEditingFinished: {
                        const number = Number(text)
                        if (Number.isFinite(number) && number < sliderRow.to)
                            sliderModel.setProperty(sliderRow.index, "from", number)
                        text = Qt.binding(() => String(sliderRow.from))
                    }
                }
                Slider {
                    objectName: "slider_" + sliderRow.name
                    Layout.fillWidth: true
                    from: sliderRow.from
                    to: sliderRow.to
                    value: sliderRow.value
                    onMoved: pane.setSlider(sliderRow.index, value)
                }
                TextField {
                    Layout.preferredWidth: 56
                    text: String(sliderRow.to)
                    font: pane.monoFont
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Highest value")
                    onEditingFinished: {
                        const number = Number(text)
                        if (Number.isFinite(number) && number > sliderRow.from)
                            sliderModel.setProperty(sliderRow.index, "to", number)
                        text = Qt.binding(() => String(sliderRow.to))
                    }
                }
                Label {
                    text: "= " + String(sliderRow.value)
                    font: pane.monoFont
                    Layout.minimumWidth: 70
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 6
        Layout.bottomMargin: 4
        spacing: 6

        component RangeField: TextField {
            required property real value
            property var apply
            Layout.preferredWidth: 84
            text: Number(value.toPrecision(5)).toString()
            font: pane.monoFont
            horizontalAlignment: TextInput.AlignRight
            onEditingFinished: {
                const number = Number(text)
                if (Number.isFinite(number))
                    apply(number)
                text = Qt.binding(() => Number(value.toPrecision(5)).toString())
            }
        }

        Label { text: "x" }
        RangeField { value: graph.xMin; apply: v => graph.setRange(v, graph.xMax, graph.yMin, graph.yMax) }
        Label { text: qsTr("to") }
        RangeField { value: graph.xMax; apply: v => graph.setRange(graph.xMin, v, graph.yMin, graph.yMax) }
        Item { Layout.fillWidth: true }
        Label { text: "y" }
        RangeField { value: graph.yMin; apply: v => graph.setRange(graph.xMin, graph.xMax, v, graph.yMax) }
        Label { text: qsTr("to") }
        RangeField { value: graph.yMax; apply: v => graph.setRange(graph.xMin, graph.xMax, graph.yMin, v) }
    }

    ColorDialog {
        id: colorDialog
        property int index: -1
        onAccepted: pane.setColor(index, String(selectedColor))
    }

    FileDialog {
        id: tableDialog
        title: qsTr("Save the table")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("CSV files (*.csv)")]
        defaultSuffix: "csv"
        onAccepted: {
            const error = graph.saveTable(selectedFile, AppSettings.graph.tableStart, AppSettings.graph.tableStep,
                                          valueTable.rowCount)
            valueTable.saveError = error
        }
    }

    FileDialog {
        id: saveDialog
        title: qsTr("Save the graph")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("PNG images (*.png)")]
        defaultSuffix: "png"
        onAccepted: {
            const path = selectedFile.toString().replace(/^file:\/\//, "")
            graph.grabToImage(result => result.saveToFile(path))
        }
    }
}
