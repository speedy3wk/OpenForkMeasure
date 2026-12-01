/**
 *  OpenForkMeasure
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
import QtQuick
import OpenForkMeasure
import OpenForkMeasure.Design as Design

// Trace drags outlive the list delegate that started them, so the trace list
// can navigate into or out of groups while the pointer is held.
Item {
    id: proxy

    final property sourceShared source
    final property SourceList origin: null
    final property bool isGroup: false
    final property bool dragging: false
    final property string label: ""
    final property color traceColor: "transparent"

    function begin(source: sourceShared, origin: SourceList, isGroup: bool): bool {
        if (!source.data)
            return false;
        proxy.source = source;
        proxy.origin = origin;
        proxy.isGroup = isGroup;
        proxy.label = source.data.name;
        proxy.traceColor = source.data.color;
        proxy.dragging = true;
        return true;
    }

    function finish(): void {
        if (!proxy.dragging)
            return;
        ghost.Drag.drop();
        proxy.dragging = false;
        proxy.origin = null;
    }

    function cancel(): void {
        ghost.Drag.cancel();
        proxy.dragging = false;
        proxy.origin = null;
    }

    objectName: "analysisTraceDragProxy"

    PointHandler {
        id: tracker

        acceptedButtons: Qt.LeftButton

        onActiveChanged: {
            if (!tracker.active)
                proxy.finish();
        }
    }

    Rectangle {
        id: ghost

        x: tracker.point.position.x - ghost.width / 2
        y: tracker.point.position.y - ghost.height / 2
        width: Math.min(220, Math.max(120, ghostLabel.implicitWidth + 32))
        height: 30
        radius: Design.Theme.radius
        visible: proxy.dragging
        opacity: 0.9
        color: Design.Theme.raised
        border.color: proxy.traceColor
        border.width: Design.Theme.borderWidthEmphasis
        Drag.active: proxy.dragging
        Drag.source: proxy
        Drag.hotSpot.x: ghost.width / 2
        Drag.hotSpot.y: ghost.height / 2

        Design.Label {
            id: ghostLabel

            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            verticalAlignment: Text.AlignVCenter
            text: proxy.label
            elide: Text.ElideRight
        }
    }
}
