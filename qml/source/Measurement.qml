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
    id: measurement

    property Core.Measurement dataModelData: dataModel.data as Core.Measurement
    propertiesComponent: MeasurementProperties {}
    height: 50
    width: (parent ? parent.width : 0)

    RowLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.rightMargin: 10

        MulticolorCheckBox {
            id: checkbox
            Layout.alignment: Qt.AlignVCenter
            checked: (measurement.dataModelData ? measurement.dataModelData.active : false)
            checkedColor: (measurement.dataModelData ? measurement.dataModelData.color : "none")

            onCheckStateChanged: {
                if (measurement.dataModel && measurement.dataModelData)
                    measurement.dataModelData.active = checked
            }
            error: (measurement.dataModelData ? measurement.dataModelData.error : false)
        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                rightPadding: 76
                elide: Text.ElideRight
                font.weight: measurement.highlight ? Font.DemiBold : Font.Normal
                text:  (measurement.dataModelData ? measurement.dataModelData.name : "")
            }

            Meter {
                dBV: (measurement.dataModelData ? measurement.dataModelData.level : 0)
                peak:(measurement.dataModelData ? measurement.dataModelData.measurementPeak : 0)
                Layout.fillWidth: true
            }

            Meter {
                dBV: (measurement.dataModelData ? measurement.dataModelData.referenceLevel : 0)
                peak:(measurement.dataModelData ? measurement.dataModelData.referencePeak : 0)
                Layout.fillWidth: true
            }
        }

        Connections {
            target: measurement.dataModelData
            function onColorChanged() {
                checkbox.checkedColor = measurement.dataModelData.color;
            }
        }

        Component.onCompleted: {
            if (!measurement.dataModel || !measurement.dataModelData) {
                return;
            }
            if (!measurement.dataModelData.isColorValid()) {
                measurement.dataModelData.color = Sources.nextColor();
            }
            measurement.dataModelData.errorChanged.connect(function(error: bool): void {
                if (error) {
                    Notifier.showError(qsTr("Can't start the %1.<br/>Device is not supported or busy.").arg(measurement.dataModelData.name));
                }
            });
        }
    }
}
