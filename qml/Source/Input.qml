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
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements
import OpenForkMeasure as Core
import OpenForkMeasure

Source {
    id: input

    property Core.InputSource dataModelData: dataModel.data as Core.InputSource

    height: 50
    width: (parent ? parent.width : 0)

    propertiesComponent: InputProperties {
    }

    RowLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter

        // These one-time side effects allocate a missing color and connect a notification callback.
        Component.onCompleted: {
            if (!input.dataModel || !input.dataModelData) {
                return;
            }
            if (!input.dataModelData.isColorValid()) {
                input.dataModelData.color = Sources.nextColor();
            }
            input.dataModelData.errorChanged.connect(function (error: bool): void {
                if (error) {
                    Notifier.showError(qsTr("Can't start the %1.<br/>Device is not supported or busy.").arg(input.dataModelData.name));
                }
            });
        }

        MulticolorCheckBox {
            id: checkbox

            Layout.alignment: Qt.AlignVCenter
            checked: (input.dataModelData ? input.dataModelData.active : false)
            checkedColor: (input.dataModelData ? input.dataModelData.color : "none")
            error: (input.dataModelData ? input.dataModelData.error : false)

            onCheckStateChanged: {
                if (input.dataModel && input.dataModelData)
                    input.dataModelData.active = checked;
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                rightPadding: 76
                elide: Text.ElideRight
                font.weight: input.highlight ? Font.DemiBold : Font.Normal
                text: (input.dataModelData ? input.dataModelData.name : "")
            }

            LevelBar {
                dBV: (input.dataModelData ? input.dataModelData.level : 0)
                peak: (input.dataModelData ? input.dataModelData.measurementPeak : 0)
                Layout.fillWidth: true
            }

            LevelBar {
                dBV: (input.dataModelData ? input.dataModelData.referenceLevel : 0)
                peak: (input.dataModelData ? input.dataModelData.referencePeak : 0)
                Layout.fillWidth: true
            }
        }

        Connections {
            function onColorChanged() {
                checkbox.checkedColor = input.dataModelData.color;
            }

            target: input.dataModelData
        }
    }
}
