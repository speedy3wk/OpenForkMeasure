/**
 *  OSM
 *  Copyright (C) 2025 Pavel Smokotnin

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
import QtQuick.Window

import OpenForkMeasure
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Source as SourceUI

Item {
    id: control

    required property Elements.PropertiesBar propertiesBar
    property var dataObject
    property Plot plot

    Repeater {
        model: SourceModel {
            list: control.dataObject && control.dataObject.data ? control.dataObject.data.sourceList : list
        }

        Rectangle {
            id: eqpoint

            required property int index
            required property var model
            property var filterData: eqpoint.model.source
            property point beginDrag
            property real pendingFrequency: 1000
            property real pendingGain: 0
            property bool responsePending: false

            function captureResponse() {
                pendingGain = control.plot.y2v(eqpoint.y + height / 2);
                pendingFrequency = control.plot.x2v(eqpoint.x + width / 2);
                responsePending = true;
            }

            function queueResponse() {
                captureResponse();
                if (!responseTimer.running) {
                    responseTimer.start();
                }
            }

            function flushResponse() {
                if (responsePending && filterData && filterData.data) {
                    responsePending = false;
                    filterData.data.setResponse(pendingFrequency, pendingGain);
                }
            }

            function updateCoordinates() {
                if (!mouseArea.drag.active) {
                    x = control.plot.v2x(filterData && filterData.data ? filterData.data.cornerFrequency : 1000) - width / 2;
                    y = control.plot.v2y(filterData && filterData.data ? filterData.data.gain : 0) - height / 2;
                }
            }

            objectName: "equalizerPoint-" + index
            width: Design.Theme.chartPointHandleSize
            height: Design.Theme.chartPointHandleSize
            z: mouseArea.drag.active || mouseArea.pressed ? 2 : 1
            color: Design.Theme.background
            radius: width / 2
            Drag.active: mouseArea.drag.active
            Drag.hotSpot.x: width / 2
            Drag.hotSpot.y: height / 2

            // Initial position depends on the complete delegate geometry.
            Component.onCompleted: {
                updateCoordinates();
            }

            Timer {
                id: responseTimer

                interval: 16

                onTriggered: eqpoint.flushResponse()
            }

            border {
                width: 1
                color: (control.dataObject && control.dataObject.data ? control.dataObject.data.color : Design.Theme.accent)
            }

            Connections {
                function onXminChanged() {
                    eqpoint.updateCoordinates();
                }

                function onXmaxChanged() {
                    eqpoint.updateCoordinates();
                }

                function onYminChanged() {
                    eqpoint.updateCoordinates();
                }

                function onYmaxChanged() {
                    eqpoint.updateCoordinates();
                }

                function onWidthChanged() {
                    eqpoint.updateCoordinates();
                }

                function onHeightChanged() {
                    eqpoint.updateCoordinates();
                }

                function onSizeChanged() {
                    eqpoint.updateCoordinates();
                }

                target: control.plot
            }

            Connections {
                function onWidthChanged() {
                    eqpoint.updateCoordinates();
                }

                function onHeightChanged() {
                    eqpoint.updateCoordinates();
                }

                target: control
            }

            Connections {
                function onCornerFrequencyChanged() {
                    eqpoint.updateCoordinates();
                }

                function onGainChanged() {
                    eqpoint.updateCoordinates();
                }

                target: (eqpoint.filterData && eqpoint.filterData.data ? eqpoint.filterData.data : target)
            }

            Design.Label {
                anchors.centerIn: parent
                text: eqpoint.index + 1
            }

            MouseArea {
                id: mouseArea

                anchors.fill: parent
                drag.target: parent
                drag.maximumX: control.width - eqpoint.width / 2
                drag.minimumX: 0 - eqpoint.width / 2
                drag.maximumY: control.height - eqpoint.height / 2
                drag.minimumY: 0 - eqpoint.height / 2

                onPressed: {
                    eqpoint.beginDrag = Qt.point(eqpoint.x, eqpoint.y);
                    mouseArea.cursorShape = Qt.ClosedHandCursor;

                    control.propertiesBar.open(eqpoint.filterData, filterProperties);
                }
                onReleased: {
                    responseTimer.stop();
                    eqpoint.captureResponse();
                    eqpoint.flushResponse();
                    mouseArea.cursorShape = Qt.OpenHandCursor;
                }
                onDoubleClicked: {
                    if (eqpoint.filterData && eqpoint.filterData.data) {
                        eqpoint.filterData.data.gain = 0;
                        eqpoint.updateCoordinates();
                        eqpoint.filterData.data.q = 0.7;
                    }
                }
                onPositionChanged: function (event) {
                    if (eqpoint.filterData && eqpoint.filterData.data) {
                        eqpoint.queueResponse();
                    }
                }
                onWheel: function (event) {
                    if (eqpoint.filterData && eqpoint.filterData.data) {
                        if (event.modifiers & Qt.ShiftModifier) {
                            if (event.angleDelta.x !== 0) {
                                eqpoint.filterData.data.q *= event.angleDelta.x > 0 ? 1.1 : 0.9;
                            } else if (event.angleDelta.y !== 0) {
                                eqpoint.filterData.data.q *= event.angleDelta.y > 0 ? 1.1 : 0.9;
                            }

                            event.accepted = true;
                        }
                    }
                }
            }
        }
    }

    Component {
        id: filterProperties

        SourceUI.FilterProperties {
        }
    }
}
