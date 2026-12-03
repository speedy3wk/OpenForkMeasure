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
import OpenForkMeasure.Design as Design

MeterTile {
    id: control

    required property PropertiesBar propertiesBar
    property MeterPlot dataSource
    property var gridRef
    property int gridRow
    property int gridColumn

    title: dataSource ? dataSource.title : ""
    titleDetail: dataSource ? dataSource.titleDetail : ""
    value: dataSource ? dataSource.value : ""
    statusText: dataSource ? dataSource.statusText : ""
    previewText: dataSource ? dataSource.previewText : ""
    previewVerdict: dataSource ? dataSource.previewVerdict : ""
    budget: dataSource ? dataSource.budget : ""
    indication: dataSource ? dataSource.indication : ""
    sourceName: dataSource ? dataSource.sourceName : ""
    threshold: dataSource ? dataSource.threshold : 0
    profileMatched: dataSource ? dataSource.profileMatched && !dataSource.atCursor : false

    DropArea {
        id: traceDrop

        objectName: "numericMeterTraceDrop"
        anchors.fill: parent
        enabled: !!control.dataSource && control.dataSource.type !== "Time" && (control.dataSource.capabilities & MeterPlot.SourceSelection) !== 0

        onEntered: function (event) {
            const drag = event.source as TraceDragProxy;
            if (!drag || drag.isGroup)
                event.accepted = false;
        }
        onDropped: function (event) {
            const drag = event.source as TraceDragProxy;
            if (drag && !drag.isGroup && control.dataSource)
                control.dataSource.source = drag.source.uuid;
            else
                event.accepted = false;
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: traceDrop.containsDrag
        z: 5
        color: "transparent"
        border.color: Design.Theme.accent
        border.width: 2
    }

    PropertiesOpener {
        propertiesBar: control.propertiesBar
        cursorShape: Qt.PointingHandCursor
        pushObject: {
            "meter": control.dataSource,
            "grid": control.gridRef,
            "row": control.gridRow,
            "column": control.gridColumn
        }

        propertiesComponent: MeterProperties {
        }

        onClicked: {
            open();
        }
    }
}
