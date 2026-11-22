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
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements
import OpenForkMeasure

Source {
    id: unionItem
    property UnionSource dataModelData: dataModel.data as UnionSource
    propertiesComponent: UnionProperties {}
    height: 50
    width: parent.width

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox
            Layout.alignment: Qt.AlignVCenter

            checkedColor: (unionItem.dataModel && unionItem.dataModelData ? unionItem.dataModelData.color : "")

            onCheckStateChanged: {
                unionItem.dataModelData.active = checked
            }
            Component.onCompleted: {
                checked = unionItem.dataModelData.active
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                font.weight: unionItem.highlight ? Font.DemiBold : Font.Normal
                text:  (unionItem.dataModel && unionItem.dataModelData ? unionItem.dataModelData.name : "")
            }

            RowLayout {
                Layout.maximumHeight: 7

                Repeater {
                    model: unionItem.dataModel && unionItem.dataModelData ? unionItem.dataModelData.count : 0

                    Rectangle {
                        id: sourceMarker
                        required property int index
                        property var source: unionItem.dataModelData ? unionItem.dataModelData.getSource(index) : null
                        color: (source && source.data ? source.data.color : "transparent")
                        width: 7
                        height: 7
                        visible: (source ? true : false)

                        Connections {
                            target: unionItem.dataModelData
                            function onModelChanged() {
                                sourceMarker.source = unionItem.dataModelData.getSource(sourceMarker.index);
                            }
                        }
                    }
                }
            }

        }

        Connections {
            target: unionItem.dataModelData
            function onColorChanged() {
                checkbox.checkedColor = unionItem.dataModelData.color;
            }
            function onActiveChanged() {
                checkbox.checked = unionItem.dataModelData ? unionItem.dataModelData.active : false;
            }
        }
    }
}
