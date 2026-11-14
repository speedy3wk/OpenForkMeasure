/**
 *  OSM
 *  Copyright (C) 2025  Pavel Smokotnin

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

Source {
    id: group

    dataModel: []
    property Core.Equalizer sharedEqualizer: dataModel.data as Core.Equalizer
    propertiesComponent: EqualizerProperties {}

    width: parent.width
    height: 50

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox
            Layout.alignment: Qt.AlignVCenter

            checkedColor: (group.sharedEqualizer ? group.sharedEqualizer.color : "")

            onCheckStateChanged: {
                if (group.sharedEqualizer) {
                    group.sharedEqualizer.active = checked
                }
            }
            Component.onCompleted: {
                checked = group.sharedEqualizer ? group.sharedEqualizer.active : false
            }

            Connections {
                target: group.sharedEqualizer
                function onColorChanged() {
                    checkbox.checkedColor = group.sharedEqualizer.color;
                }
                function onActiveChanged() {
                    checkbox.checked = group.sharedEqualizer ? group.sharedEqualizer.active : false;
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            RowLayout {

                Design.Label {
                    Layout.fillWidth: true
                    font.weight: group.highlight ? Font.DemiBold : Font.Normal
                    text:  (group.sharedEqualizer ? group.sharedEqualizer.name : "")
                }
            }
        }
    }
}
