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
import QtQuick.Controls.Basic
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: standardLineProperties

    property var dataObject
    readonly property StandardLine dataObjectData: dataObject.data
    readonly property int elementWidth: Math.max(140, Math.min(200, width / 6))

    Design.ScrollView {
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
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Standard")
                    implicitWidth: 200

                    onActivated: function (index: int) {
                        standardLineProperties.dataObjectData.mode = index;
                    }
                }

                Design.SpinBox {
                    value: standardLineProperties.dataObjectData.loudness
                    from: 20
                    to: 100
                    editable: true
                    visible: standardLineProperties.dataObjectData.mode === StandardLine.ELC

                    onValueModified: standardLineProperties.dataObjectData.loudness = value
                }

                Design.Label {
                    text: qsTr("phon")
                    visible: standardLineProperties.dataObjectData.mode === StandardLine.ELC
                    horizontalAlignment: Text.AlignLeft
                }

                Item {
                    width: 1
                    height: 1
                }

                ColorPicker {
                    color: standardLineProperties.dataObjectData.color
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("series color")

                    onColorEdited: function (selectedColor: color) {
                        standardLineProperties.dataObjectData.color = selectedColor;
                    }
                }

                NameField {
                    target: standardLineProperties.dataObject
                    implicitWidth: 100
                }
            }

            ResponsiveFlow {
                DropDown {
                    id: transformModeSelect

                    model: standardLineProperties.dataObjectData.transformModes
                    currentIndex: standardLineProperties.dataObjectData.transformMode
                    displayText: (standardLineProperties.dataObjectData.transformMode === InputOptions.LFT ? "LTW" : (transformModeSelect.width > 120 ? "Power:" : "") + currentText)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Transfrom mode")
                    implicitWidth: standardLineProperties.elementWidth

                    onActivated: function (index: int) {
                        standardLineProperties.dataObjectData.transformMode = index;
                    }
                }

                DropDown {
                    model: [44100, 48000, 96000, 192000]
                    currentIndex: model.indexOf(standardLineProperties.dataObjectData.sampleRate)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Sample rate")
                    implicitWidth: standardLineProperties.elementWidth

                    onActivated: function (index: int) {
                        standardLineProperties.dataObjectData.sampleRate = valueAt(index);
                    }
                }
            }
        }
    }
}
