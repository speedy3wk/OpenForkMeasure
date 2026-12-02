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
    property sourceShared dataObject
    property Plot plot
    readonly property Equalizer equalizer: control.dataObject.data as Equalizer

    Repeater {
        model: SourceModel {
            list: control.equalizer ? control.equalizer.sourceList : null
        }

        Rectangle {
            id: eqpoint

            required property int index
            required property sourceShared source
            readonly property FilterSource filter: eqpoint.source.data as FilterSource
            property real pendingFrequency: 1000
            property real pendingGain: 0
            property bool responsePending: false

            function captureResponse(): void {
                if (!control.plot)
                    return;
                eqpoint.pendingGain = control.plot.y2v(eqpoint.y + eqpoint.height / 2);
                eqpoint.pendingFrequency = control.plot.x2v(eqpoint.x + eqpoint.width / 2);
                eqpoint.responsePending = true;
            }

            function queueResponse(): void {
                eqpoint.captureResponse();
                if (!responseTimer.running) {
                    responseTimer.start();
                }
            }

            function flushResponse(): void {
                if (eqpoint.responsePending && eqpoint.filter) {
                    eqpoint.responsePending = false;
                    eqpoint.filter.setResponse(eqpoint.pendingFrequency, eqpoint.pendingGain);
                }
            }

            function updateCoordinates(): void {
                if (control.plot && eqpoint.filter && !mouseArea.drag.active) {
                    eqpoint.x = control.plot.v2x(eqpoint.filter.cornerFrequency) - eqpoint.width / 2;
                    eqpoint.y = control.plot.v2y(eqpoint.filter.gain) - eqpoint.height / 2;
                }
            }

            objectName: "equalizerPoint-" + index
            width: Design.Theme.chartPointHandleSize
            height: Design.Theme.chartPointHandleSize
            z: mouseArea.drag.active || mouseArea.pressed ? 2 : 1
            color: Design.Theme.background
            radius: width / 2
            visible: !!control.plot && !!eqpoint.filter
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
                color: control.equalizer ? control.equalizer.color : Design.Theme.accent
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
                function onPlotChanged() {
                    eqpoint.updateCoordinates();
                }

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

                target: eqpoint.filter
            }

            Design.Label {
                anchors.centerIn: parent
                text: eqpoint.index + 1
            }

            MouseArea {
                id: mouseArea

                anchors.fill: parent
                drag.target: eqpoint
                drag.maximumX: control.width - eqpoint.width / 2
                drag.minimumX: 0 - eqpoint.width / 2
                drag.maximumY: control.height - eqpoint.height / 2
                drag.minimumY: 0 - eqpoint.height / 2

                onPressed: {
                    mouseArea.cursorShape = Qt.ClosedHandCursor;

                    control.propertiesBar.open(eqpoint.source, filterProperties);
                }
                onReleased: {
                    responseTimer.stop();
                    eqpoint.captureResponse();
                    eqpoint.flushResponse();
                    mouseArea.cursorShape = Qt.OpenHandCursor;
                }
                onDoubleClicked: {
                    if (eqpoint.filter) {
                        eqpoint.filter.gain = 0;
                        eqpoint.updateCoordinates();
                        eqpoint.filter.q = 0.7;
                    }
                }
                onPositionChanged: {
                    if (eqpoint.filter)
                        eqpoint.queueResponse();
                }
                onWheel: function (event: WheelEvent): void {
                    if (eqpoint.filter) {
                        if (event.modifiers & Qt.ShiftModifier) {
                            if (event.angleDelta.x !== 0) {
                                eqpoint.filter.q *= event.angleDelta.x > 0 ? 1.1 : 0.9;
                            } else if (event.angleDelta.y !== 0) {
                                eqpoint.filter.q *= event.angleDelta.y > 0 ? 1.1 : 0.9;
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
