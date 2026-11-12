/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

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
import QtQuick.Controls.Material
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements

Source {
    id: item
    property var dataModelData : dataModel.data
    propertiesComponent: RemoteItemProperties {}
    height: 50
    width: parent.width

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox
            Layout.alignment: Qt.AlignVCenter

            checkedColor: (item.dataModel && item.dataModelData ? item.dataModelData.color : "")

            onCheckStateChanged: {
                item.dataModelData.active = checked
            }
            Component.onCompleted: {
                checked = item.dataModelData.active
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                font.bold: item.highlight
                text:  (item.dataModel && item.dataModelData ? item.dataModelData.name : "")
            }

            RowLayout {
                Rectangle {
                    id: indicator
                    Layout.preferredWidth: 7
                    Layout.preferredHeight: 7
                    radius: width /2
                    color: updateColor()
                    function updateColor() {
                        if (item.dataModel && item.dataModelData) {
                            switch(item.dataModelData.state) {
                                case 1:
                                    return Material.color(Material.Orange);
                                case 2:
                                    return Material.color(Material.Green);
                            }
                        }
                        //error or unknown state
                        return Material.color(Material.Red);
                    }
                    Connections {
                        target: item.dataModelData
                        function onStateChanged() {
                            indicator.color = indicator.updateColor();
                        }
                    }
                }

                Design.Label {
                    Layout.fillWidth: true
                    font.bold: item.highlight
                    font.pixelSize: 10
                    text:  (item.dataModel && item.dataModelData ? "@" + item.dataModelData.host : "")
                }
            }
        }

        Connections {
            target: item.dataModelData
            function onColorChanged() {
                checkbox.checkedColor = item.dataModelData.color;
            }
            function onActiveChanged() {
                checkbox.checked = item.dataModelData.active;
            }
        }
    }

    Design.Button {
        anchors.right: parent.right
        anchors.top: parent.top

        font.family: "Osm"
        font.bold: false
        text: "\ue808"

        font.pixelSize: 12
        rightPadding: 31
        leftPadding: 4

        background: Rectangle {
            color: "transparent"
        }

        ToolTip.visible: hovered
        ToolTip.text: qsTr("refresh data")

        onClicked: item.dataModelData.refresh();
    }
}
