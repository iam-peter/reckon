import QtQuick
import QtQuick.Controls
import Reckon
import IgittStyle as Styles

// A tool button with a Lucide icon, tinted like its text, and a tooltip.
// Small, as they sit in the bars above the graph, the lists and the
// views.
ToolButton {
    id: button

    property string iconName
    property string tip

    styles: [Styles.ButtonStyle.small]
    icon.source: iconName !== "" ? Icons.source(iconName) : ""
    icon.color: palette.buttonText
    icon.width: 16
    icon.height: 16
    display: text === "" ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
    focusPolicy: Qt.NoFocus
    ToolTip.text: tip
    ToolTip.visible: tip !== "" && hovered
    ToolTip.delay: 600
}
