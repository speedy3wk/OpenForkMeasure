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
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

Design.Popup {
    id: popup

    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Item {
        anchors.fill: parent
        anchors.rightMargin: 10
        anchors.leftMargin: 10
        anchors.bottomMargin: 10
        anchors.topMargin: 10

        ColumnLayout {
            anchors.verticalCenter: parent.verticalCenter
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 16

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: false

                Image {
                    source: "qrc:/images/icons/openforkmeasure-about.png"
                    Layout.preferredHeight: 100
                    Layout.preferredWidth: 100
                    Layout.alignment: Qt.AlignLeft | Qt.AlignTop
                    fillMode: Image.PreserveAspectFit
                }

                Item {
                    Layout.fillWidth: true
                }

                ColumnLayout {
                    Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                    Layout.fillHeight: false
                    Layout.fillWidth: false

                    Design.Label {
                        horizontalAlignment: Text.AlignHCenter
                        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                        Layout.fillWidth: true
                        font.pointSize: 20
                        text: qsTr("OpenForkMeasure %1").arg(Qt.application.version)
                    }

                    Design.Label {
                        horizontalAlignment: Text.AlignHCenter
                        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                        Layout.fillWidth: true
                        text: qsTr("Fork maintained by speedy3wk")
                    }
                }
            }

            Design.Label {
                text: qsTr("Based on Open Sound Meter by Pavel Smokotnin")
                Layout.fillHeight: false
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter

                onLinkActivated: function (link) {
                    Qt.openUrlExternally(link);
                }
            }

            Design.Label {
                text: qsTr("Licensed under GPL-3.0-or-later")
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
                Layout.fillHeight: false
                textFormat: Text.PlainText
            }
        }
    }

    MouseArea {
        anchors.right: parent.right
        anchors.top: parent.top
        cursorShape: Qt.PointingHandCursor
        implicitWidth: closeLabel.implicitWidth
        implicitHeight: closeLabel.implicitHeight

        onClicked: {
            popup.close();
        }

        Design.Label {
            id: closeLabel

            font.family: Design.Theme.iconFontFamily
            font.pointSize: Design.Theme.fontSizeGlyph
            text: "\ue803"
        }
    }
}
/*##^##
Designer {
    D{i:0;autoSize:true;height:400;width:568}
}
##^##*/
