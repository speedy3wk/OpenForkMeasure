pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: properties
    required property TimelinePlot dataObject
    property SourceList sources: Sources
    property bool fixedSource: false

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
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
                    onToggled: properties.dataObject.showExceedance = checked
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Fill each shown curve above its profile limit")
                }
                ColorPicker {
                    objectName: "timelineExceedanceColor"
                    height: 32
                    enabled: properties.dataObject.showExceedance
                    color: properties.dataObject.effectiveExceedanceColor
                    onColorEdited: function(selectedColor: color): void {
                        properties.dataObject.exceedanceColor = selectedColor;
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Exceedance color")
                }
                Design.Button {
                    objectName: "timelineReset"
                    text: qsTr("reset")
                    height: 32
                    onClicked: properties.dataObject.resetAxis()
                    ToolTip.visible: hovered
                    ToolTip.text: properties.fixedSource
                        ? qsTr("Show the whole measurement range again with the automatic level range.")
                        : qsTr("Follow the full timeline again with the automatic level range.")
                }
            }
            // Curves the source provides; running curves come from recordings.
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
                        onToggled: properties.dataObject.setCurveShown(modelData.curve, checked)
                        ToolTip.visible: hovered
                        ToolTip.text: (modelData.running ? qsTr("Running value of the recording") :
                                       qsTr("Level of each interval")) +
                                      (modelData.limitText ? " · " + modelData.limitText : "")
                    }
                }
                Design.Button {
                    objectName: "timelineDefaultCurves"
                    text: qsTr("profile curves")
                    height: 32
                    enabled: !properties.dataObject.defaultCurves
                    onClicked: properties.dataObject.resetCurves()
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Show LAeq and the curves the profile assesses")
                }
            }
            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8
                FloatSpinBox {
                    width: 170
                    visible: !properties.fixedSource
                    enabled: !properties.dataObject.autoRange
                    min: 0
                    max: properties.dataObject.xmax
                    value: properties.dataObject.xmin
                    units: "s"
                    tooltiptext: qsTr("Timeline start")
                    onValueModified: function(newValue: real): void {
                        properties.dataObject.setViewport(newValue, properties.dataObject.xmax);
                    }
                }
                FloatSpinBox {
                    width: 170
                    visible: !properties.fixedSource
                    enabled: !properties.dataObject.autoRange
                    min: properties.dataObject.xmin
                    max: properties.dataObject.xHighLimit
                    value: properties.dataObject.xmax
                    units: "s"
                    tooltiptext: qsTr("Timeline end")
                    onValueModified: function(newValue: real): void {
                        properties.dataObject.setViewport(properties.dataObject.xmin, newValue);
                    }
                }
                FloatSpinBox {
                    width: 170
                    enabled: !properties.dataObject.autoScale
                    min: properties.dataObject.yLowLimit
                    max: properties.dataObject.ymax
                    value: properties.dataObject.ymin
                    units: "dB"
                    tooltiptext: qsTr("Minimum level")
                    onValueModified: function(newValue: real): void { properties.dataObject.ymin = newValue; }
                }
                FloatSpinBox {
                    width: 170
                    enabled: !properties.dataObject.autoScale
                    min: properties.dataObject.ymin
                    max: properties.dataObject.yHighLimit
                    value: properties.dataObject.ymax
                    units: "dB"
                    tooltiptext: qsTr("Maximum level")
                    onValueModified: function(newValue: real): void { properties.dataObject.ymax = newValue; }
                }
            }
            Select {
                visible: !properties.fixedSource
                sources: properties.sources
                dataObject: properties.dataObject
                tooltip: qsTr("Show selected sources")
                Layout.preferredWidth: 240
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Interval levels and running recording values on the sample-based elapsed-time axis. Limits come from the profile rules of each curve. Missing or invalid intervals break the trace; UTC does not change its position.")
                color: Design.Theme.secondary
            }
        }
    }
}
