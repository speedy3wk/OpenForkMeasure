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
import QtQuick 2.13
import QtQuick.Controls 2.13
import QtQuick.Layouts 1.12
import QtQuick.Dialogs

import StandardLine 1.0
import SourceModel 1.0
import "qrc:/elements"
import "../Design" as Design

Item {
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
                    model: dataObjectData.modes
                    currentIndex: dataObjectData.mode
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Standard")
                    onCurrentIndexChanged: dataObjectData.mode = currentIndex;
                    implicitWidth: 200
                }

                SelectableSpinBox {
                    value: dataObjectData.loudness
                    onValueChanged: dataObjectData.loudness = value
                    from: 20
                    to: 100
                    editable: true
                    visible: dataObjectData.mode === StandardLine.ELC
                }

                Design.Label {
                    text: qsTr("phon")
                    visible: dataObjectData.mode === StandardLine.ELC

                    horizontalAlignment: Text.AlignLeft
                }

                Item {
                    Layout.fillWidth: true
                }

                ColorPicker {
                    Layout.margins: 0

                    onColorChanged: {
                        dataObjectData.color = color
                    }

                    Component.onCompleted: {
                        color = dataObjectData.color
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("series color")
                }

                NameField {
                    target: dataObject
                    implicitWidth: 100
                    Layout.alignment: Qt.AlignVCenter
                }
            }

            ResponsiveFlow {
                DropDown {
                    id: transformModeSelect
                    model: dataObjectData.transformModes
                    currentIndex: dataObjectData.transformMode
                    displayText: (dataObjectData.transformMode === Measurement.LFT ? "LTW" : (transformModeSelect.width > 120 ? "Power:" : "") + currentText)
                    enabled: !dataObjectData.limited
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Transfrom mode")
                    onCurrentIndexChanged: dataObjectData.transformMode = currentIndex;
                    implicitWidth: elementWidth

                }

                DropDown {
                    model: [44100, 48000, 96000, 192000]
                    currentIndex: model.indexOf(dataObjectData.sampleRate)
                    onCurrentValueChanged: dataObjectData.sampleRate = currentValue;
                    enabled: !dataObjectData.limited

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Sample rate")
                    implicitWidth: elementWidth
                }
            }
        }
    }
}
