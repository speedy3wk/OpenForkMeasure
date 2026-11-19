/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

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
import QtQuick.Controls
import OpenForkMeasure.Design as Design

Item {
    id: propertiesBar
    property var currentObject : null
    property Component currentComponent: null
    property string errorMessage: ""
    property string placeholderText: qsTr("Click a chart or a trace to change its properties")
    // Collapsing keeps the opened panel; hosts bound their SplitView size to collapsedHeight.
    property bool collapsed: false
    readonly property int collapsedHeight: 16
    property real expandedHeight: -1

    onCollapsedChanged: {
        // Restores the height a SplitView drag may have clamped while collapsed.
        if (!(parent && parent.parent instanceof SplitView))
            return;
        if (collapsed)
            expandedHeight = SplitView.preferredHeight;
        else if (expandedHeight > 0 && SplitView.preferredHeight !== expandedHeight)
            SplitView.preferredHeight = expandedHeight;
    }

    Rectangle {
        anchors.fill: parent
        color: Design.Theme.surface
    }

    // Kept outside the StackView so it can never linger behind an opened panel.
    Design.Label {
        objectName: "propertiesPlaceholder"
        anchors.fill: parent
        anchors.margins: 12
        visible: !propertiesBar.collapsed && propertiesStack.depth === 0
        horizontalAlignment: Label.AlignHCenter
        verticalAlignment: Label.AlignVCenter
        wrapMode: Text.Wrap
        font.pixelSize: Design.Theme.fontSizeLabel
        font.weight: Font.Light
        text: propertiesBar.errorMessage || propertiesBar.placeholderText
        color: propertiesBar.errorMessage ? Design.Theme.danger : Design.Theme.secondary
    }

    StackView {
        id: propertiesStack
        anchors.fill: parent
        anchors.margins: 12
        visible: !propertiesBar.collapsed

        replaceEnter: Transition {
            PropertyAnimation {
                property:   "opacity"
                from:       0
                to:         1
                duration:   100
            }
        }
        replaceExit: Transition {
            PropertyAnimation {
                property:   "opacity"
                from:       1
                to:         0
                duration:   100
            }
        }
    }

    // Tab in the top margin; collapsed, the whole remaining strip opens the bar again.
    AbstractButton {
        id: collapseToggle
        objectName: "propertiesCollapseToggle"
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        width: propertiesBar.collapsed ? parent.width : 64
        height: propertiesBar.collapsed ? parent.height : 12
        z: 1
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        text: propertiesBar.collapsed ? qsTr("Show properties") : qsTr("Hide properties")
        Accessible.role: Accessible.Button
        Accessible.name: text
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: text
        onClicked: propertiesBar.collapsed = !propertiesBar.collapsed
        contentItem: Item {}
        background: Item {
            Rectangle {
                anchors.centerIn: parent
                width: 40
                height: 12
                radius: Design.Theme.radiusSmall
                color: collapseToggle.down || collapseToggle.hovered ? Design.Theme.hover : "transparent"
                border.color: collapseToggle.activeFocus ? Design.Theme.accent : "transparent"
                Text {
                    anchors.centerIn: parent
                    text: "\u203A"
                    font.pixelSize: Design.Theme.fontSizeLarge
                    color: collapseToggle.hovered ? Design.Theme.foreground : Design.Theme.secondary
                    rotation: propertiesBar.collapsed ? -90 : 90
                    Behavior on rotation { NumberAnimation { duration: Design.Theme.durationNormal } }
                }
            }
        }
    }

    function open(pushObject: var, propertiesComponent: var): void {
        if (currentObject === pushObject && currentComponent === propertiesComponent)
            return;
        if (!propertiesComponent) {
            failToOpen(qsTr("Properties are unavailable for this item."));
            console.error("properties component not set for ", pushObject);
            return;
        }
        if (propertiesComponent.status !== Component.Ready) {
            failToOpen(propertiesComponent.errorString() || qsTr("Could not load properties."));
            return;
        }

        const item = propertiesStack.replace(propertiesComponent, {dataObject: pushObject});
        if (!item) {
            failToOpen(propertiesComponent.errorString() || qsTr("Could not create the properties panel."));
            return;
        }

        errorMessage = "";
        currentObject = pushObject;
        currentComponent = propertiesComponent;
    }

    function failToOpen(message: string): void {
        reset();
        errorMessage = message;
        console.error("Could not open item properties:", message);
    }

    function reset(): void {
        propertiesStack.clear();
        currentObject = null;
        currentComponent = null;
        errorMessage = "";
    }

    function clear(): void {
        reset();
    }
}
