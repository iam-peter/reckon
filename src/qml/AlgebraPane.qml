pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Reckon
import Reckon.Core

// Linear algebra to look at: the vectors and matrices among the
// variables, listed with their lengths, determinants and eigenvalues,
// drawn as arrows and as the maps they are, constructions over them
// such as line(p, q), and a line to define more.
ColumnLayout {
    id: pane

    required property Calculator calculator
    required property font monoFont
    property font uiFont: Application.font
    property alias view: view
    // What went wrong with the last line typed here.
    property string error: ""

    spacing: 4

    // Names from the side panel go into the input line.
    function insert(text: string) {
        input.remove(input.selectionStart, input.selectionEnd)
        input.insert(input.cursorPosition, text)
        input.forceActiveFocus()
    }

    function focusInput() {
        input.forceActiveFocus()
    }

    function addConstruction(text: string) {
        const list = (AppSettings.algebra.constructions ?? []).slice()
        if (!list.includes(text))
            list.push(text)
        AppSettings.algebra.constructions = list
    }

    function removeConstruction(text: string) {
        AppSettings.algebra.constructions = (AppSettings.algebra.constructions ?? []).filter(item => item !== text)
    }

    PanelHeader {
        Layout.fillWidth: true
        title: qsTr("Algebra")
        IconButton {
            objectName: "spaceButton"
            iconName: "box"
            tip: qsTr("Space, for vectors and matrices of three")
            checkable: true
            checked: view.threeD
            onToggled: AppSettings.algebra.mode = checked ? "3d" : "2d"
        }
        IconButton {
            objectName: "addVectorButton"
            iconName: "plus"
            tip: qsTr("Add vectors by clicking")
            checkable: true
            checked: view.addMode
            onToggled: view.addMode = checked
        }
        IconButton { iconName: "zoom-in"; tip: qsTr("Zoom in"); onClicked: view.zoomIn() }
        IconButton { iconName: "zoom-out"; tip: qsTr("Zoom out"); onClicked: view.zoomOut() }
        IconButton { iconName: "maximize"; tip: qsTr("Standard view"); onClicked: view.resetView() }
        IconButton {
            iconName: "hash"
            tip: qsTr("Grid")
            checkable: true
            checked: AppSettings.algebra.showGrid
            onToggled: AppSettings.algebra.showGrid = checked
        }
        IconButton {
            iconName: "copy"
            tip: qsTr("Copy the view as an image")
            onClicked: view.grabToImage(result => Clipboard.setImage(result.image))
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: 0

        ListView {
            id: objectList
            objectName: "algebraObjects"
            Layout.preferredWidth: Math.min(240, pane.width * 0.35)
            Layout.fillHeight: true
            model: view.objects
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            delegate: Item {
                id: entry

                required property var modelData
                readonly property bool shown: modelData.shown
                readonly property bool construction: modelData.kind === "construction"
                readonly property bool failed: (modelData.error ?? "") !== ""

                width: ListView.view.width
                implicitHeight: lines.implicitHeight + 10
                height: implicitHeight
                // Three dimensions in the plane: listed, but drawn only in space.
                opacity: modelData.drawn || failed ? 1 : 0.55

                ColumnLayout {
                    id: lines
                    x: 8
                    y: 5
                    width: parent.width - 12
                    spacing: 1

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        Rectangle {
                            implicitWidth: 12
                            implicitHeight: 12
                            radius: 6
                            color: entry.shown ? entry.modelData.color : "transparent"
                            border.color: entry.modelData.color
                            border.width: 1.5
                        }
                        Label {
                            Layout.fillWidth: entry.construction
                            text: entry.modelData.name
                            font.family: pane.monoFont.family
                            font.pointSize: pane.monoFont.pointSize
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: !entry.construction
                            text: entry.modelData.text
                            font: pane.monoFont
                            color: Theme.expression
                            elide: Text.ElideRight
                        }
                        IconButton {
                            iconName: entry.shown ? "eye" : "eye-off"
                            tip: entry.shown ? qsTr("Hide") : qsTr("Show")
                            onClicked: view.setShown(entry.modelData.name, !entry.shown)
                        }
                        IconButton {
                            visible: entry.construction
                            iconName: "x"
                            tip: qsTr("Remove")
                            onClicked: pane.removeConstruction(entry.modelData.name)
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: 18
                        text: entry.modelData.drawn || entry.failed ? entry.modelData.info
                                                                    : qsTr("%1 · drawn in space").arg(entry.modelData.info)
                        font.pointSize: pane.uiFont.pointSize - 1
                        color: entry.failed ? Theme.error : Theme.preview
                        elide: Text.ElideRight
                    }
                }

                // A click puts the name into the input line.
                TapHandler {
                    enabled: !entry.construction
                    onTapped: pane.insert(entry.modelData.name)
                }
            }

            Label {
                anchors.fill: parent
                anchors.margins: 12
                visible: objectList.count === 0
                text: qsTr("No vectors or matrices yet. Vectors of two or three numbers and square matrices of two or three rows show here.")
                wrapMode: Text.WordWrap
                color: Theme.preview
            }
        }

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 1
            color: Theme.separator
        }

        AlgebraView {
            id: view
            objectName: "algebraView"
            Layout.fillWidth: true
            Layout.fillHeight: true
            calculator: pane.calculator
            constructions: AppSettings.algebra.constructions ?? []
            hidden: AppSettings.algebra.hidden ?? []
            // A point dragged rewrites its construction; eyes hide things.
            onConstructionsEdited: AppSettings.algebra.constructions = constructions
            onHiddenEdited: AppSettings.algebra.hidden = hidden
            mode: AppSettings.algebra.mode
            showGrid: AppSettings.algebra.showGrid
            colors: Theme.curves
            backgroundColor: Theme.graphBackground
            gridColor: Theme.graphGrid
            axisColor: Theme.graphAxis
            textColor: Theme.graphAxis
            font: pane.uiFont
        }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.rightMargin: 6
        Layout.bottomMargin: 4
        spacing: 6

        TextField {
            id: input
            objectName: "algebraInput"
            Layout.fillWidth: true
            font: pane.monoFont
            placeholderText: qsTr("v = [2, 1]   A = [0 -1; 1 0]   l = line(p, q)   intersect(l, m)")
            // A construction is drawn; anything else goes into the history,
            // where it binds like anything typed there.
            onAccepted: {
                if (text.trim() === "")
                    return
                if (view.isConstruction(text)) {
                    const problem = view.constructionError(text)
                    if (problem === "") {
                        pane.addConstruction(text.trim())
                        pane.error = ""
                        text = ""
                    } else {
                        pane.error = problem
                    }
                    return
                }
                if (pane.calculator.evaluate(text)) {
                    pane.error = ""
                    text = ""
                } else {
                    pane.error = pane.calculator.error
                }
            }
            onTextEdited: pane.error = ""
        }
    }

    Label {
        Layout.fillWidth: true
        Layout.leftMargin: 8
        Layout.bottomMargin: 4
        visible: pane.error !== ""
        text: pane.error
        color: Theme.error
        elide: Text.ElideRight
    }
}
