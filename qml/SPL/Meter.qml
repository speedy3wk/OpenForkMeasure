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
import OpenForkMeasure
import OpenForkMeasure.Elements

MeterTile {
    id: control
    required property PropertiesBar propertiesBar
    property MeterPlot dataSource
    property var gridRef
    property int gridRow
    property int gridColumn
    title: dataSource ? dataSource.title : ""
    value: dataSource ? dataSource.value : ""
    statusText: dataSource ? dataSource.statusText : ""
    previewText: dataSource ? dataSource.previewText : ""
    indication: dataSource ? dataSource.indication : ""
    sourceName: dataSource ? dataSource.sourceName : ""
    threshold: dataSource ? dataSource.threshold : 0

    PropertiesOpener {
       propertiesBar: control.propertiesBar
       propertiesComponent: MeterProperties {}
       cursorShape: Qt.PointingHandCursor
       pushObject: {"meter": control.dataSource, "grid": control.gridRef, "row": control.gridRow, "column": control.gridColumn}
       onClicked: {
           open();
       }
    }
}
