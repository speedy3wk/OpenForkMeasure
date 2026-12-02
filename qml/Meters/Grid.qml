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
import OpenForkMeasure
import OpenForkMeasure.Elements

Item {
    id: control

    // Optional: a chart without a properties bar still shows its tiles.
    property PropertiesBar propertiesBar: null
    property alias settings: meterTableModel.settings
    // The source list the tiles read from. The analysis uses the global list;
    // a measurement view supplies its own with the observed source.
    property SourceList sourceList: Sources
    // Pins every tile to one source. Empty means the list's first source.
    property alias sourceId: meterTableModel.sourceId
    // The profile's assessment rules; matching tiles are marked and use the rule's limit.
    property alias rules: meterTableModel.rules
    property alias profileName: meterTableModel.profileName
    property alias measurementsMode: meterTableModel.measurementsMode
    property alias historyMode: meterTableModel.historyMode

    function ownsProperties(object: var): bool {
        return object && object.grid === view;
    }

    anchors.fill: parent

    TableView {
        id: view

        property int cellWidth: Math.max(1, Math.floor(width / Math.max(1, columns)) - columnSpacing)
        property int cellHeight: Math.max(1, Math.floor(height / Math.max(1, rows)) - rowSpacing)

        function updateCellLayout(): void {
            forceLayout();
        }

        objectName: "numericMeterGrid"
        anchors.fill: parent
        columnSpacing: 6
        rowSpacing: 6
        clip: false
        reuseItems: true
        columnWidthProvider: function (): real {
            return control.width > 0 ? cellWidth : 1;
        }
        rowHeightProvider: function (): real {
            return control.height > 0 ? cellHeight : 1;
        }

        model: MeterTableModel {
            id: meterTableModel

            sourceList: control.sourceList
        }
        delegate: Meter {
            required property int row
            required property int column
            required property MeterPlot meter

            propertiesBar: control.propertiesBar
            gridRef: view
            gridRow: row
            gridColumn: column
            dataSource: meter
        }

        onCellWidthChanged: Qt.callLater(updateCellLayout)
        onCellHeightChanged: Qt.callLater(updateCellLayout)

        Connections {
            function onRowsAboutToBeRemoved(parent: var, first: int, last: int): void {
                const bar = control.propertiesBar;
                const current = bar && bar.currentObject;
                if (control.ownsProperties(current) && current.row >= first && current.row <= last)
                    bar.reset();
            }

            function onColumnsAboutToBeRemoved(parent: var, first: int, last: int): void {
                const bar = control.propertiesBar;
                const current = bar && bar.currentObject;
                if (control.ownsProperties(current) && current.column >= first && current.column <= last)
                    bar.reset();
            }

            target: meterTableModel
        }
    }
}
