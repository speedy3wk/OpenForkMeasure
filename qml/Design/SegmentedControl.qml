pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

// macOS-style segmented control. `model` is a list of {value, text}.
Rectangle {
    id: control
    property var model: []
    property string currentValue: ""
    property string objectNamePrefix: "segment_"
    signal activated(string value)
    component SegmentButton: Button {
        property real naturalWidth
    }

    // Equal segment widths, measured with the selected (semibold) weight so selection never reflows.
    readonly property real segmentWidth: {
        let widest = 0;
        for (let i = 0; i < segments.count; ++i) {
            const item = segments.itemAt(i) as SegmentButton;
            if (item)
                widest = Math.max(widest, item.naturalWidth);
        }
        return widest;
    }
    implicitHeight: row.implicitHeight + 4
    implicitWidth: row.implicitWidth + 4
    radius: Theme.radius
    color: Theme.surface
    border.color: Theme.border
    Accessible.role: Accessible.PageTabList
    RowLayout {
        id: row
        anchors.fill: parent
        anchors.margins: 2
        spacing: Theme.spacingTiny
        Repeater {
            id: segments
            model: control.model
            delegate: SegmentButton {
                id: segment
                required property var modelData
                objectName: control.objectNamePrefix + modelData.value
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                naturalWidth: Math.ceil(metrics.advanceWidth) + leftPadding + rightPadding
                Layout.preferredWidth: control.segmentWidth
                implicitWidth: control.segmentWidth
                implicitHeight: Math.max(26, implicitContentHeight + topPadding + bottomPadding)
                topPadding: 3
                bottomPadding: 3
                leftPadding: 14
                rightPadding: 14
                text: modelData.text
                checkable: true
                checked: control.currentValue === modelData.value
                font.weight: checked ? Font.DemiBold : Font.Normal
                Accessible.role: Accessible.PageTab
                TextMetrics {
                    id: metrics
                    font: segment.font.pixelSize > 0 ?
                        Qt.font({family: segment.font.family, pixelSize: segment.font.pixelSize, weight: Font.DemiBold}) :
                        Qt.font({family: segment.font.family, pointSize: segment.font.pointSize, weight: Font.DemiBold})
                    text: segment.modelData.text
                }
                onClicked: {
                    checked = Qt.binding(function(): bool { return control.currentValue === segment.modelData.value; });
                    control.activated(modelData.value);
                }
                background: Rectangle {
                    radius: Theme.radius - 2
                    color: segment.checked ? Theme.raised : segment.hovered ? Theme.selection : "transparent"
                    border.color: segment.activeFocus ? Theme.accent : segment.checked ? Theme.border : "transparent"
                }
            }
        }
    }
}
