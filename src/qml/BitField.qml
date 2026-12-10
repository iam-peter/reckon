pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Reckon
import Reckon.Core

// The 64 bits of the expression being typed, or of the last result when
// there is none, in two's complement. Clicking a bit flips it; the number
// it makes replaces the expression.
ColumnLayout {
    id: field

    required property Calculator calculator
    required property string expression
    required property font monoFont

    // The text the bits now make, for the expression line.
    signal valueRequested(string text)

    readonly property var current: {
        void field.calculator.ans // a new result has other bits
        return field.calculator.bitField(field.expression)
    }
    readonly property bool valid: current.bits !== undefined
    readonly property string bits: valid ? current.bits : "0".repeat(64)

    spacing: 2

    function request(bits: string) {
        field.valueRequested(field.calculator.bitsText(bits, true))
    }
    // Bit `index`, 0 the lowest, flipped.
    function toggle(index: int) {
        const at = 63 - index
        request(bits.substring(0, at) + (bits[at] === "1" ? "0" : "1") + bits.substring(at + 1))
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 4

        // Bytes from the highest, as many to a row as fit: 4, 2 or 1.
        Grid {
            id: grid

            readonly property int byteWidth: 8 * 15 + 6 + 4
            readonly property int room: field.width - buttons.implicitWidth - 8
            columns: room >= 4 * byteWidth + 3 * columnSpacing ? 4 : room >= 2 * byteWidth + columnSpacing ? 2 : 1
            columnSpacing: 6
            rowSpacing: 2
            opacity: field.valid ? 1 : 0.45

            Repeater {
                model: 8
                delegate: Column {
                    id: byteColumn
                    required property int index
                    // Its lowest bit.
                    readonly property int low: (7 - index) * 8
                    spacing: 0

                    Row {
                        spacing: 4
                        Repeater {
                            model: 2
                            delegate: Row {
                                id: nibble
                                required property int index
                                spacing: 1
                                Repeater {
                                    model: 4
                                    delegate: Rectangle {
                                        id: bit
                                        required property int index
                                        readonly property int number: byteColumn.low + (1 - nibble.index) * 4 + (3 - index)
                                        readonly property bool set: field.bits[63 - number] === "1"
                                        objectName: "bit" + number
                                        width: 15
                                        height: 18
                                        radius: 2
                                        color: set ? Theme.number : "transparent"
                                        border.color: Theme.separator
                                        Label {
                                            anchors.centerIn: parent
                                            text: bit.set ? "1" : "0"
                                            font.family: field.monoFont.family
                                            font.pointSize: field.monoFont.pointSize - 2
                                            color: bit.set ? Theme.graphBackground : Theme.preview
                                        }
                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            hoverEnabled: true
                                            onClicked: field.toggle(bit.number)
                                            ToolTip.visible: containsMouse
                                            ToolTip.delay: 600
                                            ToolTip.text: qsTr("Bit %1").arg(bit.number)
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Label {
                        width: parent.width
                        text: byteColumn.low
                        horizontalAlignment: Text.AlignRight
                        font.pointSize: field.monoFont.pointSize - 3
                        color: Theme.preview
                    }
                }
            }
        }

        Item { Layout.fillWidth: true }

        GridLayout {
            id: buttons
            Layout.alignment: Qt.AlignTop
            columns: 2
            rowSpacing: 2
            columnSpacing: 2
            component BitButton: Button {
                flat: true
                implicitWidth: 44
                implicitHeight: 26
                padding: 2
            }
            BitButton {
                text: "0"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Clear all bits")
                onClicked: field.request("0".repeat(64))
            }
            BitButton {
                text: "~"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Invert all bits")
                onClicked: field.request(field.bits.split("").map(b => b === "1" ? "0" : "1").join(""))
            }
            BitButton {
                text: "«"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Shift left by one")
                onClicked: field.request(field.bits.substring(1) + "0")
            }
            BitButton {
                text: "»"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Shift right by one, keeping the sign")
                onClicked: field.request(field.bits[0] + field.bits.substring(0, 63))
            }
        }
    }
    Label {
        Layout.fillWidth: true
        visible: !field.valid
        text: qsTr("Only a whole number that fits in 64 bits has bits to show.")
        color: Theme.preview
        font.pointSize: field.monoFont.pointSize - 2
        elide: Text.ElideRight
    }
}
