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
import QtQuick 2.0
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.12
import QtQml.Models 2.15

Drawer {
    id: drawer

    width: righttab.width
    height: applicationWindow.height

    interactive: true
    edge: Qt.RightEdge

    readonly property var entries: [
        { action: appActions.toggleMode, separator: true },
        { action: appActions.newProject },
        { action: appActions.saveProject },
        { action: appActions.openProject },
        { action: appActions.importData, separator: true },
        { action: appActions.addMeasurement },
        { action: appActions.addMath },
        { action: appActions.addStandardLine },
        { action: appActions.addFilter },
        { action: appActions.addEqualizer },
        { action: appActions.addWindowing },
        { action: appActions.addGroup, separator: true },
        { action: appActions.toggleTarget },
        { action: appActions.calculator, separator: true },
        { action: appActions.recording },
        { action: appActions.toggleAppearance, separator: true },
        { action: appActions.shortcuts },
        { action: appActions.about }
    ]

    ColumnLayout {
        id: content
        anchors.fill: parent

        Image {
            source: "qrc:/images/icons/openforkmeasure-80.png"
            Layout.preferredHeight: 50
            Layout.preferredWidth: 50
            Layout.alignment: Qt.AlignCenter
            Layout.topMargin: 20;
        }

        ListView {
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignHCenter
            Layout.margins: 0
            spacing: 0
            clip: true
            ScrollIndicator.vertical: ScrollIndicator {}

            delegate: ColumnLayout {
                required property var modelData
                anchors.left: parent.left
                anchors.right: parent.right
                visible: modelData.action.enabled
                height: visible ? implicitHeight : 0
                Button {
                    action: modelData.action
                    onClicked: drawer.close()
                    flat: true
                    Layout.fillWidth: true
                }
                ToolSeparator {
                    visible: !!modelData.separator
                    orientation: Qt.Horizontal
                    Layout.fillWidth: true
                }
            }
            model: drawer.entries
        }
    }
}
