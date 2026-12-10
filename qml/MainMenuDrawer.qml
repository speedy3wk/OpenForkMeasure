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
pragma ComponentBehavior: Bound

import QtQuick
import OpenForkMeasure.Design as Design
import QtQuick.Controls.Basic
import QtQuick.Layouts

Design.Drawer {
    id: drawer

    required property AppActions actions
    readonly property var entries: [
        {
            action: drawer.actions.toggleMode,
            separator: true
        },
        {
            action: drawer.actions.newProject
        },
        {
            action: drawer.actions.saveProject
        },
        {
            action: drawer.actions.openProject
        },
        {
            action: drawer.actions.importData,
            separator: true
        },
        {
            action: drawer.actions.addInput
        },
        {
            action: drawer.actions.addMath
        },
        {
            action: drawer.actions.addStandardLine
        },
        {
            action: drawer.actions.addFilter
        },
        {
            action: drawer.actions.addEqualizer
        },
        {
            action: drawer.actions.addWindowing
        },
        {
            action: drawer.actions.addGroup,
            separator: true
        },
        {
            action: drawer.actions.toggleTarget
        },
        {
            action: drawer.actions.calculator,
            separator: true
        },
        {
            action: drawer.actions.recording
        },
        {
            action: drawer.actions.toggleAppearance
        },
        {
            action: drawer.actions.resetLayout,
            separator: true
        },
        {
            action: drawer.actions.shortcuts
        },
        {
            action: drawer.actions.about
        }
    ]

    interactive: true
    edge: Qt.LeftEdge
    topPadding: SafeArea.margins.top
    bottomPadding: SafeArea.margins.bottom
    leftPadding: SafeArea.margins.left

    ColumnLayout {
        id: content

        anchors.fill: parent

        Image {
            source: "qrc:/images/icons/openforkmeasure-80.png"
            Layout.preferredHeight: 50
            Layout.preferredWidth: 50
            Layout.alignment: Qt.AlignCenter
            Layout.topMargin: 20
        }

        ListView {
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignHCenter
            Layout.margins: 0
            spacing: 0
            clip: true
            model: drawer.entries

            ScrollIndicator.vertical: ScrollIndicator {
            }
            delegate: ColumnLayout {
                id: entry

                required property var modelData

                anchors.left: parent.left
                anchors.right: parent.right
                visible: entry.modelData.action.enabled
                height: visible ? implicitHeight : 0

                Design.Button {
                    action: entry.modelData.action
                    text: entry.modelData.action.text.replace(/&/g, "")
                    flat: true
                    Layout.fillWidth: true

                    onClicked: drawer.close()
                }

                ToolSeparator {
                    visible: entry.modelData.separator === true
                    orientation: Qt.Horizontal
                    Layout.fillWidth: true
                }
            }
        }
    }
}
