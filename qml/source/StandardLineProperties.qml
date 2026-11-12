/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: standardLineProperties
    property var dataObject
    property var dataObjectData : dataObject.data
    readonly property int elementWidth: Math.max(140, Math.min(200, width / 6))

    ScrollView {
        id: propertiesScroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            spacing: 8
            width: propertiesScroll.availableWidth

            ResponsiveFlow {

                DropDown {
                    id: modeSelect
                    model: standardLineProperties.dataObjectData.modes
                    currentIndex: standardLineProperties.dataObjectData.mode
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Standard")
                    onCurrentIndexChanged: standardLineProperties.dataObjectData.mode = currentIndex;
                    implicitWidth: 200
                }

                SelectableSpinBox {
                    value: standardLineProperties.dataObjectData.loudness
                    onValueChanged: standardLineProperties.dataObjectData.loudness = value
                    from: 20
                    to: 100
                    editable: true
                    visible: standardLineProperties.dataObjectData.mode === StandardLine.ELC
                }

                Design.Label {
                    text: qsTr("phon")
                    visible: standardLineProperties.dataObjectData.mode === StandardLine.ELC

                    horizontalAlignment: Text.AlignLeft
                }

                Item {
                    Layout.fillWidth: true
                }

                ColorPicker {
                    Layout.margins: 0

                    onColorChanged: {
                        standardLineProperties.dataObjectData.color = color
                    }

                    Component.onCompleted: {
                        color = standardLineProperties.dataObjectData.color
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("series color")
                }

                NameField {
                    target: standardLineProperties.dataObject
                    implicitWidth: 100
                    Layout.alignment: Qt.AlignVCenter
                }
            }

            ResponsiveFlow {
                DropDown {
                    id: transformModeSelect
                    model: standardLineProperties.dataObjectData.transformModes
                    currentIndex: standardLineProperties.dataObjectData.transformMode
                    displayText: (standardLineProperties.dataObjectData.transformMode === MeasurementOptions.LFT ? "LTW" : (transformModeSelect.width > 120 ? "Power:" : "") + currentText)
                    enabled: !standardLineProperties.dataObjectData.limited
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Transfrom mode")
                    onCurrentIndexChanged: standardLineProperties.dataObjectData.transformMode = currentIndex;
                    implicitWidth: standardLineProperties.elementWidth

                }

                DropDown {
                    model: [44100, 48000, 96000, 192000]
                    currentIndex: model.indexOf(standardLineProperties.dataObjectData.sampleRate)
                    onCurrentValueChanged: standardLineProperties.dataObjectData.sampleRate = currentValue;
                    enabled: !standardLineProperties.dataObjectData.limited

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Sample rate")
                    implicitWidth: standardLineProperties.elementWidth
                }
            }
        }
    }
}
