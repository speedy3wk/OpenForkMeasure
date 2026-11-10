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
import QtQuick 2.7
import QtQuick.Controls 2.12
import QtQuick.Controls.Material 2.12
import "Design" as Design

Item {
    id: propertiesBar
    property var currentObject : null
    property var currentQml : null
    property int loadRequest: 0
    property string errorMessage: ""

    Rectangle {
        anchors.fill: parent
        color: Design.Theme.surface
    }

    // Kept outside the StackView so it can never linger behind an opened panel.
    Design.Label {
        objectName: "propertiesPlaceholder"
        anchors.fill: parent
        anchors.margins: 12
        visible: propertiesStack.depth === 0
        horizontalAlignment: Label.AlignHCenter
        verticalAlignment: Label.AlignVCenter
        wrapMode: Text.Wrap
        font.pixelSize: 13
        font.weight: Font.Light
        text: propertiesBar.errorMessage || qsTr("Select an item in the right bar to change its properties")
        color: propertiesBar.errorMessage ? Design.Theme.danger : Design.Theme.secondary
    }

    StackView {
        id: propertiesStack
        anchors.fill: parent
        anchors.margins: 12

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

    function open(pushObject, propertiesQml) {
        if (currentObject === pushObject && currentQml === propertiesQml)
            return;
        if (!propertiesQml) {
            failToOpen(qsTr("Properties are unavailable for this item."));
            console.error("qml not set for ", pushObject);
            return;
        }

        const request = ++loadRequest;
        const component = Qt.createComponent(propertiesQml, Component.PreferSynchronous);
        if (component.status === Component.Loading) {
            component.statusChanged.connect(function() {
                if (component.status !== Component.Loading)
                    finishOpen(component, pushObject, propertiesQml, request);
            });
            return;
        }
        finishOpen(component, pushObject, propertiesQml, request);
    }

    function finishOpen(component, pushObject, propertiesQml, request) {
        if (request !== loadRequest)
            return;
        if (component.status !== Component.Ready) {
            failToOpen(component.errorString() || qsTr("Could not load properties."));
            return;
        }

        const initialProperties = {dataObject: pushObject};
        const item = propertiesStack.replace(component, initialProperties);
        if (!item) {
            failToOpen(component.errorString() || qsTr("Could not create the properties panel."));
            return;
        }

        errorMessage = "";
        currentObject = pushObject;
        currentQml = propertiesQml;
    }

    function failToOpen(message) {
        reset();
        errorMessage = message;
        console.error("Could not open item properties:", message);
    }

    function reset() {
        propertiesStack.clear();
        currentObject = null;
        currentQml = null;
        errorMessage = "";
        ++loadRequest;
    }

    function clear() {
        reset();
    }
}
