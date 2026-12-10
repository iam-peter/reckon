pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Reckon
import Reckon.Core
import IgittStyle as Styles

ModalDialog {
    id: dialog

    width: 520
    // The labels before the fields, as wide in every section, so that the
    // fields line up.
    readonly property real labelWidth: Math.max(expressionsLabel.implicitWidth, angleLabel.implicitWidth)

    title: qsTr("Settings")
    // Every setting takes effect at once, so there is nothing to confirm.
    closeButton: true

    contentItem: BoundedScrollView {
        id: scroller

        implicitWidth: 480
        implicitHeight: Math.min(form.implicitHeight, 560)
        contentWidth: availableWidth

        // In the dialog's right padding, beside the controls and not over
        // them, so they keep the same margin on both sides.
        ScrollBar.vertical: ScrollBar {
            parent: scroller
            x: scroller.width + (dialog.rightPadding - width) / 2
            y: scroller.topPadding
            height: scroller.availableHeight
        }

        ColumnLayout {
            id: form

            width: parent.width
            spacing: 8

            Label {
                text: qsTr("Appearance")
                font.bold: true
            }
            GridLayout {
                columns: 2
                columnSpacing: 12

                Label { text: qsTr("Theme"); Layout.preferredWidth: dialog.labelWidth }
                // The system's light or dark, then every theme by name.
                ComboBox {
                    objectName: "themeSetting"
                    Layout.fillWidth: true
                    textRole: "name"
                    valueRole: "id"
                    model: [{id: "system", name: qsTr("System")}].concat(Styles.Themes.available)
                    // Again once the model is there.
                    currentIndex: count > 0 ? Math.max(0, indexOfValue(Styles.Themes.theme)) : -1
                    onActivated: Styles.Themes.theme = currentValue
                }
                Item {}
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.bottomMargin: 4
                    spacing: 6

                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Your own themes go in %1 as JSON files, see docs/THEMES.md. "
                                   + "Reckon reads them again whenever they change.").arg(Styles.Themes.folder)
                        color: Styles.TokenInterface.semantics.text_muted
                    }
                    Label {
                        objectName: "themeErrors"
                        Layout.fillWidth: true
                        visible: Styles.Themes.errors.length > 0
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: Styles.Themes.errors.join("\n")
                        color: Styles.TokenInterface.semantics.danger_default
                    }
                    Button {
                        styles: [Styles.ButtonStyle.small]
                        text: qsTr("Open the theme folder")
                        onClicked: Qt.openUrlExternally(Styles.Themes.openFolder())
                    }
                }
            }

            Label {
                text: qsTr("Results")
                font.bold: true
                Layout.topMargin: 8
            }
            GridLayout {
                columns: 2
                columnSpacing: 12

                Label { id: angleLabel; text: qsTr("Angle unit"); Layout.preferredWidth: dialog.labelWidth }
                ComboBox {
                    Layout.fillWidth: true
                    model: [qsTr("Radians"), qsTr("Degrees")]
                    currentIndex: AppSettings.calculator.angleUnit
                    onActivated: index => AppSettings.calculator.angleUnit = index
                }
                Label { text: qsTr("Format"); Layout.preferredWidth: dialog.labelWidth }
                ComboBox {
                    Layout.fillWidth: true
                    model: [qsTr("General"), qsTr("Fixed"), qsTr("Scientific"), qsTr("Engineering"),
                            qsTr("Binary"), qsTr("Octal"), qsTr("Hexadecimal")]
                    currentIndex: AppSettings.calculator.resultFormat
                    onActivated: index => AppSettings.calculator.resultFormat = index
                }
                Label { text: qsTr("Decimals"); Layout.preferredWidth: dialog.labelWidth }
                ComboBox {
                    Layout.fillWidth: true
                    readonly property list<int> values: [-1, 2, 3, 4, 8, 12, 15]
                    model: [qsTr("Automatic"), "2", "3", "4", "8", "12", "15"]
                    currentIndex: Math.max(0, values.indexOf(AppSettings.calculator.precision))
                    onActivated: index => AppSettings.calculator.precision = values[index]
                }
            }
            CheckBox {
                text: qsTr("Group digits in threes")
                checked: AppSettings.calculator.groupDigits
                onToggled: AppSettings.calculator.groupDigits = checked
            }

            Label {
                text: qsTr("Editor")
                font.bold: true
                Layout.topMargin: 8
            }
            CheckBox {
                text: qsTr("Show the result while typing")
                checked: AppSettings.calculator.autoCalc
                onToggled: AppSettings.calculator.autoCalc = checked
            }
            CheckBox {
                text: qsTr("Complete names of functions and variables")
                checked: AppSettings.calculator.autoComplete
                onToggled: AppSettings.calculator.autoComplete = checked
            }
            CheckBox {
                text: qsTr("Color the expression")
                checked: AppSettings.calculator.highlight
                onToggled: AppSettings.calculator.highlight = checked
            }
            CheckBox {
                text: qsTr("Restore the session at startup")
                checked: AppSettings.calculator.restoreSession
                onToggled: AppSettings.calculator.restoreSession = checked
            }

            Label {
                text: qsTr("Fonts")
                font.bold: true
                Layout.topMargin: 8
            }
            GridLayout {
                columns: 3
                columnSpacing: 12

                Label { text: qsTr("Interface"); Layout.preferredWidth: dialog.labelWidth }
                ComboBox {
                    Layout.fillWidth: true
                    model: Qt.fontFamilies()
                    currentIndex: Math.max(0, model.indexOf(AppSettings.fonts.uiFamily))
                    onActivated: index => AppSettings.fonts.uiFamily = model[index]
                }
                SpinBox {
                    from: 6
                    to: 30
                    value: AppSettings.fonts.uiSize
                    onValueModified: AppSettings.fonts.uiSize = value
                }
                Label { id: expressionsLabel; text: qsTr("Expressions"); Layout.preferredWidth: dialog.labelWidth }
                ComboBox {
                    Layout.fillWidth: true
                    model: Qt.fontFamilies()
                    currentIndex: Math.max(0, model.indexOf(AppSettings.fonts.codeFamily))
                    onActivated: index => AppSettings.fonts.codeFamily = model[index]
                }
                SpinBox {
                    from: 6
                    to: 30
                    value: AppSettings.fonts.codeSize
                    onValueModified: AppSettings.fonts.codeSize = value
                }
                Label { text: qsTr("Results"); Layout.preferredWidth: dialog.labelWidth }
                Item { Layout.fillWidth: true }
                SpinBox {
                    from: 6
                    to: 40
                    value: AppSettings.fonts.resultSize
                    onValueModified: AppSettings.fonts.resultSize = value
                }
            }
            Button {
                text: qsTr("Defaults: Inter and JetBrains Mono")
                onClicked: {
                    AppSettings.fonts.uiFamily = "Inter"
                    AppSettings.fonts.uiSize = 10
                    AppSettings.fonts.codeFamily = "JetBrains Mono"
                    AppSettings.fonts.codeSize = 11
                    AppSettings.fonts.resultSize = 13
                }
            }
        }
    }
}
