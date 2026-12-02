/**
 *  OSM
 *  Copyright (C) 2023  Pavel Smokotnin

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
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: windowingProperties

    property var dataObject
    readonly property Windowing dataObjectData: dataObject.data
    readonly property int elementWidth: Math.max(140, Math.min(200, width / 5))

    Design.ScrollView {
        id: propertiesScroll

        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        contentHeight: windowingColumn.implicitHeight
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: windowingColumn

            spacing: 8
            width: propertiesScroll.availableWidth

            ResponsiveFlow {
                DropDown {
                    model: ["Time", "Frequency"]
                    currentIndex: windowingProperties.dataObjectData.domain
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Take data from")
                    implicitWidth: windowingProperties.elementWidth

                    onActivated: function (index: int) {
                        windowingProperties.dataObjectData.domain = index;
                    }
                }

                Design.DoubleSpinBox {
                    id: wideSpinBox

                    from: 0.1
                    to: 10000
                    units: "ms"
                    value: windowingProperties.dataObjectData.wide
                    tooltiptext: qsTr("Wide of Tukey window, ms")
                    implicitWidth: windowingProperties.elementWidth
                    visible: windowingProperties.dataObjectData.domain === 0

                    onValueModified: function (newValue: real) {
                        windowingProperties.dataObjectData.wide = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: offsetSpinBox

                    from: -2000
                    to: 2000
                    units: "ms"
                    value: windowingProperties.dataObjectData.offset
                    tooltiptext: qsTr("offset zero point, ms")
                    implicitWidth: windowingProperties.elementWidth
                    visible: windowingProperties.dataObjectData.domain === 0

                    onValueModified: function (newValue: real) {
                        windowingProperties.dataObjectData.offset = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    value: windowingProperties.dataObjectData.minFrequency
                    from: 0
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    tooltiptext: qsTr("min frequency")
                    implicitWidth: windowingProperties.elementWidth
                    visible: windowingProperties.dataObjectData.domain === 1

                    onValueModified: function (newValue: real) {
                        windowingProperties.dataObjectData.minFrequency = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    value: windowingProperties.dataObjectData.maxFrequency
                    from: 0
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    tooltiptext: qsTr("max frequency")
                    implicitWidth: windowingProperties.elementWidth
                    visible: windowingProperties.dataObjectData.domain === 1

                    onValueModified: function (newValue: real) {
                        windowingProperties.dataObjectData.maxFrequency = newValue;
                    }
                }

                Item {
                    width: 1
                    height: 1
                }

                ColorPicker {
                    id: colorPicker

                    color: windowingProperties.dataObjectData.color

                    onColorEdited: function (selectedColor: color) {
                        windowingProperties.dataObjectData.color = selectedColor;
                    }
                }

                NameField {
                    implicitWidth: 130
                    target: windowingProperties.dataObject
                }
            }

            Design.Divider {
            }

            Design.SectionHeader {
                text: qsTr("Source and transform")
            }

            ResponsiveFlow {
                DropDown {
                    currentIndex: {
                        model.indexOf(windowingProperties.dataObjectData.sourceId);
                    }
                    textRole: "title"
                    valueRole: "source"
                    implicitWidth: windowingProperties.elementWidth

                    model: SourceModel {
                        id: sourceModel

                        addNone: false
                        filter: windowingProperties.dataObjectData.uuid
                        noneTitle: "None"
                        unrollGroups: true
                        list: Sources
                    }

                    onActivated: function (index: int) {
                        windowingProperties.dataObjectData.source = model.getShared(index);
                    }
                }

                DropDown {
                    id: modeSelect

                    model: [
                        {
                            text: "FFT 8",
                            enabled: true
                        },
                        {
                            text: "FFT 9",
                            enabled: true
                        },
                        {
                            text: "FFT 10",
                            enabled: true
                        },
                        {
                            text: "FFT 11",
                            enabled: true
                        },
                        {
                            text: "FFT 12",
                            enabled: true
                        },
                        {
                            text: "FFT 13",
                            enabled: true
                        },
                        {
                            text: "FFT 14",
                            enabled: true
                        },
                        {
                            text: "FFT 15",
                            enabled: true
                        },
                        {
                            text: "FFT 16",
                            enabled: true
                        },
                        {
                            text: "LTW 1",
                            enabled: windowingProperties.dataObjectData.domain === 0
                        },
                        {
                            text: "LTW 2",
                            enabled: windowingProperties.dataObjectData.domain === 0
                        },
                        {
                            text: "LTW 3",
                            enabled: windowingProperties.dataObjectData.domain === 0
                        },
                    ]
                    textRole: "text"
                    currentIndex: windowingProperties.dataObjectData.mode
                    implicitWidth: windowingProperties.elementWidth
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Transfrom mode")

                    delegate: ColoredMenuItem {
                        required property var modelData
                        required property int index

                        width: ListView.view.width
                        text: modelData[modeSelect.textRole]
                        enabled: modelData["enabled"]
                        font.weight: modeSelect.currentIndex === index ? Font.DemiBold : Font.Normal
                        highlighted: modeSelect.highlightedIndex === index
                        hoverEnabled: modeSelect.hoverEnabled
                    }

                    onActivated: function (index: int) {
                        windowingProperties.dataObjectData.mode = index;
                    }
                }

                DropDown {
                    id: windowSelect

                    model: windowingProperties.dataObjectData.windows
                    currentIndex: windowingProperties.dataObjectData.window
                    visible: windowingProperties.dataObjectData.domain === 0
                    implicitWidth: windowingProperties.elementWidth
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("window function")

                    onActivated: function (index: int) {
                        windowingProperties.dataObjectData.window = index;
                    }
                }

                Item {
                    width: 1
                    height: 1
                }

                Design.Button {
                    compact: true
                    text: qsTr("Store")
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("store current result")

                    onClicked: {
                        if (!Sources.storeInOrigin(windowingProperties.dataObject))
                            Notifier.showError(Sources.traceError);
                    }
                }
            }
        }
    }
}
