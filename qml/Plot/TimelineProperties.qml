pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: properties

    required property TimelinePlot dataObject
    property SourceList sources: Sources
    property bool fixedSource: false

    Design.ScrollView {
        id: scroll

        anchors.fill: parent
        contentWidth: availableWidth
        contentHeight: propertiesColumn.implicitHeight
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: propertiesColumn

            width: scroll.availableWidth
            spacing: 8

            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8

                Design.CheckBox {
                    text: qsTr("Follow full timeline")
                    visible: !properties.fixedSource
                    checked: properties.dataObject.autoRange

                    onToggled: properties.dataObject.autoRange = checked
                }

                Design.CheckBox {
                    text: qsTr("Automatic level range")
                    checked: properties.dataObject.autoScale

                    onToggled: properties.dataObject.autoScale = checked
                }

                Design.CheckBox {
                    objectName: "timelineShowExceedance"
                    text: qsTr("Highlight exceedance")
                    checked: properties.dataObject.showExceedance
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Fill each shown curve above its profile limit")

                    onToggled: properties.dataObject.showExceedance = checked
                }

                ColorPicker {
                    objectName: "timelineExceedanceColor"
                    compact: true
                    enabled: properties.dataObject.showExceedance
                    color: properties.dataObject.effectiveExceedanceColor
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Exceedance color")

                    onColorEdited: function (selectedColor: color): void {
                        properties.dataObject.exceedanceColor = selectedColor;
                    }
                }

                Design.ComboBox {
                    id: timeAxis

                    readonly property list<var> choices: [
                        {
                            text: qsTr("Automatic"),
                            mode: TimelinePlot.Automatic
                        },
                        {
                            text: qsTr("Clock time"),
                            mode: TimelinePlot.Clock
                        },
                        {
                            text: qsTr("Elapsed time"),
                            mode: TimelinePlot.Relative
                        }
                    ]

                    objectName: "timelineTimeAxis"
                    compact: true
                    implicitContentWidthPolicy: ComboBox.WidestText
                    model: choices.map(function (choice: var): string {
                        return choice.text;
                    })
                    currentIndex: Math.max(0, choices.findIndex(function (choice: var): bool {
                        return choice.mode === properties.dataObject.timeAxis;
                    }))
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: properties.dataObject.clockAvailable ? qsTr("Time axis: clock time of the recording or elapsed time. Automatic uses the clock time, except for the last minutes of a live input.") : qsTr("Time axis: no trustworthy clock for the shown sources, so it shows elapsed time.")

                    onActivated: function (index: int): void {
                        properties.dataObject.timeAxis = timeAxis.choices[index].mode;
                    }
                }

                Design.Button {
                    objectName: "timelineReset"
                    text: qsTr("reset")
                    compact: true
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: properties.fixedSource ? qsTr("Show the whole measurement range again with the automatic level range.") : qsTr("Follow the full timeline again with the automatic level range.")

                    onClicked: properties.dataObject.resetAxis()
                }
            }

            // Curves the shown sources provide.
            Design.Divider {
            }

            Design.SectionHeader {
                text: qsTr("Curves")
            }

            Flow {
                objectName: "timelineCurves"
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8

                Repeater {
                    model: properties.dataObject.curveEntries

                    delegate: Design.CheckBox {
                        required property timelineCurveEntry modelData

                        objectName: "timelineCurve" + modelData.curve
                        text: modelData.name
                        checked: modelData.shown
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: (modelData.running ? qsTr("Running value since start or reset") : qsTr("Level of each interval")) + (modelData.limitText ? " · " + modelData.limitText : "")

                        onToggled: properties.dataObject.setCurveShown(modelData.curve, checked)
                    }
                }

                Design.Button {
                    objectName: "timelineDefaultCurves"
                    text: qsTr("profile curves")
                    compact: true
                    enabled: !properties.dataObject.defaultCurves
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Show LAeq and the curves the profile assesses")

                    onClicked: properties.dataObject.resetCurves()
                }
            }

            Design.Divider {
            }

            Design.SectionHeader {
                text: qsTr("View range")
            }

            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8

                Design.DoubleSpinBox {
                    width: 170
                    visible: !properties.fixedSource
                    enabled: !properties.dataObject.autoRange
                    min: 0
                    max: properties.dataObject.xmax
                    value: properties.dataObject.xmin
                    units: "s"
                    tooltiptext: qsTr("Timeline start")

                    onValueModified: function (newValue: real): void {
                        properties.dataObject.setViewport(newValue, properties.dataObject.xmax);
                    }
                }

                Design.DoubleSpinBox {
                    width: 170
                    visible: !properties.fixedSource
                    enabled: !properties.dataObject.autoRange
                    min: properties.dataObject.xmin
                    max: properties.dataObject.xHighLimit
                    value: properties.dataObject.xmax
                    units: "s"
                    tooltiptext: qsTr("Timeline end")

                    onValueModified: function (newValue: real): void {
                        properties.dataObject.setViewport(properties.dataObject.xmin, newValue);
                    }
                }

                Design.DoubleSpinBox {
                    width: 170
                    enabled: !properties.dataObject.autoScale
                    min: properties.dataObject.yLowLimit
                    max: properties.dataObject.ymax
                    value: properties.dataObject.ymin
                    units: "dB"
                    tooltiptext: qsTr("Minimum level")

                    onValueModified: function (newValue: real): void {
                        properties.dataObject.ymin = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    width: 170
                    enabled: !properties.dataObject.autoScale
                    min: properties.dataObject.ymin
                    max: properties.dataObject.yHighLimit
                    value: properties.dataObject.ymax
                    units: "dB"
                    tooltiptext: qsTr("Maximum level")

                    onValueModified: function (newValue: real): void {
                        properties.dataObject.ymax = newValue;
                    }
                }
            }

            Select {
                visible: !properties.fixedSource
                sources: properties.sources
                dataObject: properties.dataObject
                tooltip: qsTr("Show selected sources")
                Layout.preferredWidth: 240
            }
        }
    }
}
