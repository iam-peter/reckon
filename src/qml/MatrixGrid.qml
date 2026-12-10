pragma ComponentBehavior: Bound

import QtQuick

// A matrix as mathematics writes it: its elements in right-aligned
// columns between square brackets.
Item {
    id: grid

    // Rows, each a list of the formatted elements.
    property var rows: []
    property font font
    property color color

    readonly property int columns: rows.length > 0 ? rows[0].length : 0
    readonly property real bracket: Math.max(4, cells.rowHeight * 0.25)

    implicitWidth: cells.implicitWidth + 2 * (bracket + 6)
    implicitHeight: cells.implicitHeight + 6

    // [ and ]: a line with a tick at either end.
    Repeater {
        model: 2
        Item {
            required property int index
            x: index === 0 ? 0 : grid.width - width
            width: grid.bracket
            height: grid.height
            Rectangle { x: index === 0 ? 0 : parent.width - width; width: 1.5; height: parent.height; color: grid.color }
            Rectangle { width: parent.width; height: 1.5; color: grid.color }
            Rectangle { y: parent.height - height; width: parent.width; height: 1.5; color: grid.color }
        }
    }

    Grid {
        id: cells
        readonly property real rowHeight: metrics.height
        x: grid.bracket + 6
        y: 3
        columns: Math.max(1, grid.columns)
        columnSpacing: metrics.advanceWidth * 2
        rowSpacing: 0
        horizontalItemAlignment: Grid.AlignRight

        Repeater {
            model: {
                const cells = []
                for (let r = 0; r < grid.rows.length; ++r) {
                    const row = grid.rows[r]
                    for (let c = 0; c < row.length; ++c)
                        cells.push(row[c])
                }
                return cells
            }
            Text {
                required property string modelData
                text: modelData
                font: grid.font
                color: grid.color
            }
        }
    }

    TextMetrics {
        id: metrics
        font: grid.font
        text: "0"
    }
}
