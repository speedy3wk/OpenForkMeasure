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
import QtQuick.Controls.Basic
import OpenForkMeasure.Design as Design

Item {
    id: propertiesBar

    property var currentObject: null
    property Component currentComponent: null
    property string errorMessage: ""
    property string placeholderText: qsTr("Click a chart or a trace to change its properties")
    // Collapsing keeps the opened panel; hosts bound their SplitView size to collapsedHeight.
    property bool collapsed: false
    readonly property int collapsedHeight: 16
    property real expandedHeight: -1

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

        // Panels without a data object (target trace, remote) declare no dataObject property.
        const item = propertiesStack.replace(propertiesComponent, pushObject === undefined ? {} : {
            dataObject: pushObject
        });
        if (!item) {
            failToOpen(propertiesComponent.errorString() || qsTr("Could not create the properties panel."));
            return;
        }

        errorMessage = "";
        currentObject = pushObject;
        currentComponent = propertiesComponent;
    }

    // Sidebar items reveal a collapsed bar; charts and meters use open() so resizing and drag & drop keep the layout.
    function openExpanded(pushObject: var, propertiesComponent: var): void {
        collapsed = false;
        open(pushObject, propertiesComponent);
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
        font.pointSize: Design.Theme.fontSizeLabel
        font.weight: Font.Light
        text: propertiesBar.errorMessage || propertiesBar.placeholderText
        color: propertiesBar.errorMessage ? Design.Theme.danger : Design.Theme.secondary
    }

    StackView {
        id: propertiesStack

        objectName: "propertiesStack"
        anchors.fill: parent
        anchors.margins: 12
        visible: !propertiesBar.collapsed

        replaceEnter: Transition {
            PropertyAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: 100
            }
        }
        replaceExit: Transition {
            PropertyAnimation {
                property: "opacity"
                from: 1
                to: 0
                duration: 100
            }
        }
    }

    CollapseToggle {
        objectName: "propertiesCollapseToggle"
        edge: Qt.TopEdge
        collapsed: propertiesBar.collapsed
        collapsedText: qsTr("Show properties")
        expandedText: qsTr("Hide properties")

        onClicked: propertiesBar.collapsed = !propertiesBar.collapsed
    }
}
