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
import QtQuick 2.12
import QtQuick.Layouts 1.12
import QtQuick.Controls 2.1
import QtQuick.Controls.Material 2.1
import "../" as Root
import OpenForkMeasure 1.0;

Rectangle {
    id: control
    property MeterPlot dataSource
    property var gridRef
    property int gridRow
    property int gridColumn
    border.width: 1
    border.color: applicationAppearance.darkMode ? "#34363D" : "#D9DCE2"
    color: applicationAppearance.darkMode ? "#1B1C20" : "#F5F6F8"

    ColumnLayout {
        id: meter
        anchors.fill: parent

        property int heightPart: height / (preview.visible ? 7 : status.visible ? 5 : 4)
        spacing: 0

        Label {
            Layout.fillWidth: true
            Layout.preferredHeight: meter.heightPart

            text: dataSource ? dataSource.title : "";
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignBottom
            elide: Text.ElideRight
        }

        Label {
            objectName: "numericMeterValue"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0

            color:
                dataSource && dataSource.indication === "red" ? Material.color(Material.Red) :
                dataSource && dataSource.indication === "yellow" ? Material.color(Material.Amber) :
                dataSource && dataSource.indication === "unknown" ? Material.color(Material.Grey) :
                dataSource && dataSource.indication === "green" ? Material.color(Material.LightGreen) :
                dataSource && (dataSource.value > dataSource.threshold) ?
                    Material.color(Material.Red) :
                    Material.color(Material.LightGreen)

            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter

            text: dataSource ? dataSource.value : ""

            font.pixelSize: {(2 * height < parent.width ? meter.heightPart * 2 : parent.width / 3)}
            fontSizeMode: Text.Fit
            minimumPixelSize: 10
            clip: true
            font.capitalization: Font.AllUppercase
        }

        Label {
            id: status
            objectName: "numericMeterStatus"
            Layout.fillWidth: true
            Layout.preferredHeight: meter.heightPart
            visible: text.length > 0
            text: dataSource ? dataSource.statusText : ""
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            font.pixelSize: Math.max(10, Math.min(12, meter.heightPart))
        }

        Label {
            id: preview
            objectName: "numericMeterPreview"
            Layout.fillWidth: true
            Layout.preferredHeight: meter.heightPart * 2
            Layout.minimumWidth: 0
            visible: text.length > 0
            text: dataSource ? dataSource.previewText : ""
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: 12
            fontSizeMode: Text.Fit
            minimumPixelSize: 9
            clip: true
        }

        Label {
            Layout.fillWidth: true
            Layout.preferredHeight: meter.heightPart

            text: dataSource ? dataSource.sourceName : ""
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    Root.PropertiesOpener {
       propertiesQml: "qrc:/SPL/MeterProperties.qml"
       cursorShape: Qt.PointingHandCursor
       pushObject: {"meter": control.dataSource, "grid": gridRef, "row": gridRow, "column": gridColumn}
       onClicked: {
           open();
       }
    }
}
