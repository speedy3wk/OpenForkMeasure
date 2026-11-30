/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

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
import OpenForkMeasure.Design as Design
import QtQuick.Window
import QtQuick.Layouts
import OpenForkMeasure.Elements
import OpenForkMeasure

Item {
    id: targetTrace
    required property PropertiesBar propertiesBar
    height: 50
    width: parent.width

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox
            objectName: "targetTraceCheckbox"
            Layout.alignment: Qt.AlignVCenter

            checkedColor: TargetTraceModel.color

            onCheckStateChanged: {
                TargetTraceModel.active = checked
            }
            Component.onCompleted: {
                checked = TargetTraceModel.active
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                text: qsTr("Target Trace")

                PropertiesOpener {
                   propertiesBar: targetTrace.propertiesBar
                   expandBar: true
                   propertiesComponent: TargetTraceProperties {}
                   onClicked: {
                       open();
                   }
                }
            }
        }

    }
}
