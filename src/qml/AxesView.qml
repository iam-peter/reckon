pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Reckon
import Reckon.Core

// One axes of a script's figure: its title, its legend, its labels and
// the graph between them.
ColumnLayout {
    id: view

    required property Axes axes
    required property Calculator calculator
    required property font uiFont
    required property font monoFont
    property alias graph: axesGraph
    // The axes' series, each with its color, the palette's where the
    // script gave none, and what is wrong with it.
    readonly property var entries: axes ? axes.entries.map((entry, i) => Object.assign({}, entry, {
        color: entry.color !== "" ? entry.color : String(Theme.curveColor(i)),
        error: axesGraph.errors[i] ?? "",
    })) : []

    spacing: 2

    Label {
        objectName: "figureTitle"
        Layout.fillWidth: true
        Layout.leftMargin: 8
        Layout.rightMargin: 8
        visible: text !== ""
        text: view.axes?.title ?? ""
        font.pointSize: view.uiFont.pointSize + 1
        font.bold: true
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
    }

    // Which line is which series, once the script asked for a legend;
    // what is wrong with a curve shows anyway. calc.plot's curves have
    // their expressions shown, as they always had.
    Flow {
        objectName: "figureLegend"
        Layout.fillWidth: true
        Layout.leftMargin: 8
        Layout.rightMargin: 8
        spacing: 12

        Repeater {
            model: view.entries
            delegate: Row {
                id: legendItem
                required property var modelData
                visible: modelData.error !== ""
                         || (view.axes.legend ? modelData.inLegend : !view.axes.fitted)
                spacing: 5
                SeriesSwatch {
                    anchors.verticalCenter: parent.verticalCenter
                    kind: legendItem.modelData.kind
                    color: legendItem.modelData.color
                    lineStyle: legendItem.modelData.lineStyle
                    lineWidth: legendItem.modelData.lineWidth
                    marker: legendItem.modelData.marker
                    markerSize: legendItem.modelData.markerSize
                    markerEdge: legendItem.modelData.markerEdge
                    markerFace: legendItem.modelData.markerFace
                    edgeColor: legendItem.modelData.edgeColor
                    faceAlpha: legendItem.modelData.faceAlpha
                    background: Theme.graphBackground
                    fallback: Theme.graphAxis
                }
                Label {
                    text: legendItem.modelData.error !== ""
                          ? `${legendItem.modelData.label}: ${legendItem.modelData.error}`
                          : legendItem.modelData.label
                    font: legendItem.modelData.isData ? view.uiFont : view.monoFont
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
            visible: (view.axes?.yLabel ?? "") !== ""
            Layout.fillHeight: true
            implicitWidth: yLabel.implicitHeight + 4
            Label {
                id: yLabel
                objectName: "figureYLabel"
                anchors.centerIn: parent
                rotation: -90
                text: view.axes?.yLabel ?? ""
                color: Theme.graphAxis
            }
        }

        GraphView {
            id: axesGraph
            objectName: "scriptGraph"
            Layout.fillWidth: true
            Layout.fillHeight: true
            calculator: view.calculator
            axes: view.axes
            seriesColors: Theme.curves
            showGrid: !view.axes || view.axes.grid < 0 ? AppSettings.graph.showGrid : view.axes.grid === 1
            backgroundColor: Theme.graphBackground
            gridColor: Theme.graphGrid
            axisColor: Theme.graphAxis
            textColor: Theme.graphAxis
            font: view.uiFont
        }
    }

    Label {
        objectName: "figureXLabel"
        Layout.fillWidth: true
        visible: text !== ""
        text: view.axes?.xLabel ?? ""
        color: Theme.graphAxis
        horizontalAlignment: Text.AlignHCenter
    }
}
