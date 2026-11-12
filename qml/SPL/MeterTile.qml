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
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Controls.Material
import OpenForkMeasure

Rectangle {
    id: control
    property string title
    property string value
    property string statusText
    property string previewText
    property string indication
    property string sourceName
    property real threshold
    border.width: 1
    border.color: ApplicationAppearance.darkMode ? "#34363D" : "#D9DCE2"
    color: ApplicationAppearance.darkMode ? "#1B1C20" : "#F5F6F8"

    ColumnLayout {
        id: meter
        anchors.fill: parent

        property int heightPart: height / (preview.visible ? 7 : status.visible ? 5 : 4)
        spacing: 0

        Label {
            Layout.fillWidth: true
            Layout.preferredHeight: meter.heightPart

            text: control.title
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
                control.indication === "red" ? Material.color(Material.Red) :
                control.indication === "yellow" ? Material.color(Material.Amber) :
                control.indication === "unknown" ? Material.color(Material.Grey) :
                control.indication === "green" ? Material.color(Material.LightGreen) :
                Number(control.value) > control.threshold ?
                    Material.color(Material.Red) :
                    Material.color(Material.LightGreen)

            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter

            text: control.value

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
            text: control.statusText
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
            text: control.previewText
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: 12
            fontSizeMode: Text.Fit
            minimumPixelSize: 9
            clip: true
        }

        Label {
            Layout.fillWidth: true
            Layout.preferredHeight: meter.heightPart

            text: control.sourceName
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
}
