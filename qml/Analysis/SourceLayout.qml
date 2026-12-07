/**
 *  OSM
 *  Copyright (C) 2024  Pavel Smokotnin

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
import QtQuick.Controls.Basic
import QtQml

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Source
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Menu as Menu

ListView {
    id: sideList

    required property PropertiesBar propertiesBar
    required property TraceDragProxy dragProxy
    required property bool analysisActive
    required property int springLoadInterval
    property SourceList sources: null
    property bool selectionMode: false
    property list<string> selectedTraceIds: []
    property int metadataRevision: 0

    signal groupOpenRequested(var group)

    function moveDraggedTo(drag: TraceDragProxy, destination: SourceList): void {
        const origin = drag.origin;
        if (origin && destination && origin !== destination && !origin.moveItemTo(drag.source.uuid, destination))
            Notifier.showError(origin.traceError);
    }

    function selectTrace(id: string, selected: bool): void {
        const key = String(id);
        const without = selectedTraceIds.filter(function (value: string): bool {
            return value !== key;
        });
        selectedTraceIds = selected ? without.concat([key]) : without;
    }

    function selectAllTraces(favoritesOnly: bool): void {
        const ids = [];
        for (let i = 0; sources && i < sources.count; ++i) {
            const source = sources.get(i);
            if (source && source.data && (!favoritesOnly || sources.traceFavorite(source.uuid)))
                ids.push(String(source.uuid));
        }
        selectedTraceIds = ids;
    }

    function pruneSelection() {
        const available = [];
        for (let i = 0; sources && i < sources.count; ++i) {
            const source = sources.get(i);
            if (source && source.data)
                available.push(String(source.uuid));
        }
        selectedTraceIds = selectedTraceIds.filter(function (id: string): bool {
            return available.indexOf(id) >= 0;
        });
    }

    objectName: "analysisTraceList"
    // Leaves room for the highlight frame, which extends spacingTiny above and below the row.
    spacing: Design.Theme.spacingSmall
    topMargin: Design.Theme.spacingTiny
    bottomMargin: Design.Theme.spacingTiny
    interactive: !sideList.dragProxy.dragging
    reuseItems: false
    clip: true
    currentIndex: -1

    model: SourceModel {
        id: sourceModel

        unrollGroups: false
        list: sideList.sources
    }
    delegate: Component {
        TraceDragArea {
            id: dragArea

            required property int index
            required property string name
            property bool held: false
            property int swipeStart: 0
            readonly property bool protectedTrace: sideList.metadataRevision >= 0 && sideList.sources && source && sideList.sources.traceProtected(source.uuid)
            readonly property bool favoriteTrace: sideList.metadataRevision >= 0 && sideList.sources && source && sideList.sources.traceFavorite(source.uuid)
            readonly property bool localGroupRow: dragArea.name === "Group"
            readonly property bool groupRow: dragArea.localGroupRow || dragArea.name === "RemoteGroup" || dragArea.name === "Equalizer"

            function removeSource() {
                if (!source || !sideList.sources.canRemoveTrace(source.uuid)) {
                    Notifier.showError(qsTr("This trace or a trace in its group is protected."));
                    return;
                }
                if (sideList.propertiesBar.currentObject === source)
                    sideList.propertiesBar.reset();
                sideList.sources.removeItem(source.uuid);
            }

            objectName: source ? "analysisTrace-" + String(source.uuid).replace(/[{}]/g, "") : ""
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            height: content.height
            clip: true
            cursorShape: Qt.PointingHandCursor
            hoverEnabled: true
            // Without a drag target the list would otherwise steal the held pointer and flick.
            preventStealing: dragArea.held

            Behavior on height {
                NumberAnimation {
                    duration: 200
                }
            }

            onPressAndHold: {
                if (sideList.selectionMode || !sideList.sources)
                    return;
                if (!sideList.dragProxy.begin(sideList.sources.get(dragArea.index), sideList.sources, dragArea.name === "Group" || dragArea.name === "RemoteGroup"))
                    return;
                dragArea.held = true;
                content.opacity = 0.4;
            }
            onCanceled: {
                dragArea.held = false;
                content.opacity = 1;
            }
            onReleased: {
                if (sideList.selectionMode || dragArea.held) {
                    // The drag proxy delivers the drop when the pointer is released.
                    dragArea.held = false;
                    content.opacity = 1;
                    return;
                }
                //onClick open properties
                if (loaded.status == Loader.Ready && loaded.traceItem && loaded.traceItem.dataModel && loaded.traceItem.propertiesComponent) {
                    sideList.propertiesBar.openExpanded(loaded.traceItem.dataModel, loaded.traceItem.propertiesComponent);
                }
                //swipe delete:
                if ((swipeStart - mouseX) / content.width >= 1) {
                    dragArea.removeSource();
                    content.opacity = 1;
                } else if ((swipeStart - mouseX) / content.width <= -0.5) {
                    content.opacity = 0;
                    content.height = 0;
                } else {
                    content.opacity = 1;
                }
            }
            onClicked: function (e) {
                if (sideList.currentIndex !== dragArea.index && e.button === Qt.LeftButton) {
                    sideList.currentIndex = dragArea.index;
                    sideList.forceActiveFocus();
                }
                if (sideList.currentIndex === dragArea.index && e.button === Qt.RightButton) {
                    sideList.currentIndex = -1;
                }
            }
            onPressed: {
                swipeStart = mouseX;
            }
            onDoubleClicked: {
                if ((dragArea.name === "Group" || dragArea.name === "RemoteGroup" || dragArea.name === "Equalizer") && source.data) {
                    sideList.groupOpenRequested(source);
                }
            }
            onPositionChanged: {
                if (pressed && !dragArea.held && !sideList.selectionMode) {
                    let opacity = 1 - Math.abs(mouseX - swipeStart) / content.width;
                    if (opacity > 0.6)
                        opacity = 1.0;
                    content.opacity = opacity;
                }
            }

            anchors {
                left: parent ? parent.left : undefined
                right: parent ? parent.right : undefined
            }

            Item {
                id: content

                height: loaded.height

                anchors {
                    left: parent.left
                    right: parent.right
                }

                Loader {
                    id: loaded

                    property var modelData: dragArea.source
                    property bool modelHighlight: dragArea.index == sideList.currentIndex
                    readonly property Source traceItem: item as Source

                    anchors.left: parent.left
                    anchors.leftMargin: sideList.selectionMode ? 30 : 0
                    anchors.right: parent.right
                    sourceComponent: {
                        switch (dragArea.name) {
                        case "Input":
                            return inputDelegate;
                        case "Stored":
                            return storedDelegate;
                        case "Union":
                            return unionDelegate;
                        case "StandardLine":
                            return standardLineDelegate;
                        case "Filter":
                            return filterDelegate;
                        case "Equalizer":
                            return equalizerDelegate;
                        case "Windowing":
                            return windowingDelegate;
                        case "Group":
                            return groupDelegate;
                        case "RemoteItem":
                        case "RemoteGroup":
                        case "RemoteStored":
                        case "RemoteInput":
                            return remoteItemDelegate;
                        default:
                            console.log("unknow model " + dragArea.name);
                            return;
                        }
                    }

                    Component {
                        id: inputDelegate

                        Input {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }

                    Component {
                        id: storedDelegate

                        Stored {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }

                    Component {
                        id: unionDelegate

                        Union {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }

                    Component {
                        id: standardLineDelegate

                        StandardLine {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }

                    Component {
                        id: filterDelegate

                        Filter {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }

                    Component {
                        id: equalizerDelegate

                        Equalizer {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }

                    Component {
                        id: windowingDelegate

                        Windowing {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }

                    Component {
                        id: groupDelegate

                        Group {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }

                    Component {
                        id: remoteItemDelegate

                        RemoteItem {
                            width: loaded.width
                            dataModel: loaded.modelData
                            highlight: loaded.modelHighlight
                        }
                    }
                }

                MouseArea {
                    anchors.fill: loaded
                    z: 2
                    visible: sideList.selectionMode

                    onClicked: sideList.selectTrace(String(dragArea.source.uuid), sideList.selectedTraceIds.indexOf(String(dragArea.source.uuid)) < 0)
                }

                Design.CheckBox {
                    objectName: dragArea.source ? "analysisTraceSelect-" + String(dragArea.source.uuid).replace(/[{}]/g, "") : ""
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    width: 30
                    z: 4
                    visible: sideList.selectionMode
                    checked: sideList.selectedTraceIds.indexOf(String(dragArea.source.uuid)) >= 0
                    Accessible.name: qsTr("Select trace %1").arg(dragArea.source && dragArea.source.data ? dragArea.source.data.name : "")

                    onClicked: sideList.selectTrace(String(dragArea.source.uuid), checked)
                }

                Design.Button {
                    id: cloneButton

                    font.family: Design.Theme.iconFontFamily
                    text: "\uf24d"
                    anchors.right: spacer.left
                    anchors.verticalCenter: parent.verticalCenter
                    flat: true
                    width: 32
                    height: 32
                    padding: 0
                    z: 3
                    font.pointSize: Design.Theme.fontSizeLarge
                    visible: !sideList.selectionMode && (dragArea.source && dragArea.source.data ? dragArea.source.data.cloneable : false)
                    Accessible.name: qsTr("Duplicate trace")

                    background: Rectangle {
                        radius: Design.Theme.radiusSmall
                        color: cloneButton.down ? Color.transparent(Design.Theme.accent, 0.22) : cloneButton.hovered ? Color.transparent(Design.Theme.accent, 0.12) : "transparent"
                        border.color: cloneButton.activeFocus ? Design.Theme.accent : "transparent"
                    }

                    onClicked: {
                        sideList.sources.cloneItem(dragArea.source);
                    }
                }

                Rectangle {
                    id: spacer

                    width: 6
                    color: "transparent"

                    anchors {
                        top: parent.top
                        bottom: parent.bottom
                        right: deleteButton.left
                    }
                }

                Design.Button {
                    id: deleteButton

                    objectName: dragArea.source ? "analysisTraceDelete-" + String(dragArea.source.uuid).replace(/[{}]/g, "") : ""
                    font.family: Design.Theme.iconFontFamily
                    text: "\ue801"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    flat: true
                    width: 32
                    height: 32
                    padding: 0
                    z: 3
                    font.pointSize: Design.Theme.fontSizeLarge
                    visible: !sideList.selectionMode
                    enabled: !dragArea.protectedTrace
                    Accessible.name: qsTr("Delete trace")

                    background: Rectangle {
                        radius: Design.Theme.radiusSmall
                        color: deleteButton.down ? Design.Theme.dangerHover : deleteButton.hovered ? Design.Theme.dangerPressed : "transparent"
                        border.color: deleteButton.activeFocus ? Design.Theme.accent : "transparent"
                    }

                    onClicked: {
                        if (!sideList.sources.canRemoveTrace(dragArea.source.uuid)) {
                            Notifier.showError(qsTr("This trace or a trace in its group is protected."));
                            return;
                        }
                        deleteTraceConfirmation.openFor(dragArea);
                    }
                }

                Row {
                    anchors.right: cloneButton.left
                    anchors.rightMargin: 3
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 3
                    spacing: 3
                    visible: !sideList.selectionMode

                    Design.Label {
                        visible: dragArea.favoriteTrace
                        font.family: Design.Theme.iconFontFamily
                        font.pointSize: Design.Theme.fontSizeCaption
                        text: "\uf005"
                        color: Design.Theme.accent
                        Accessible.name: qsTr("Favorite trace")
                    }

                    Design.Label {
                        visible: dragArea.protectedTrace
                        font.family: Design.Theme.iconFontFamily
                        font.pointSize: Design.Theme.fontSizeCaption
                        text: "\uf023"
                        color: Design.Theme.secondary
                        Accessible.name: qsTr("Protected trace")
                    }
                }

                Design.ToolTip {
                    text: dragArea.protectedTrace ? qsTr("Protected trace") : qsTr("Delete source")
                    visible: deleteButton.hovered
                    y: bottomPadding - deleteButton.height
                    x: content.width - rightPadding - availableWidth - leftMargin - rightMargin
                }

                Design.ToolTip {
                    text: qsTr("clone source")
                    visible: cloneButton.hovered
                    y: bottomPadding - cloneButton.height
                    x: content.width - rightPadding - availableWidth - leftMargin - rightMargin
                }
            }

            Timer {
                id: groupSpring

                interval: sideList.springLoadInterval

                onTriggered: {
                    if (rowDrop.containsDrag)
                        sideList.groupOpenRequested(dragArea.source);
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                height: 3
                width: groupSpring.running ? parent.width : 0
                visible: rowDrop.containsDrag && dragArea.groupRow
                color: Design.Theme.accent

                Behavior on width {
                    enabled: groupSpring.running

                    NumberAnimation {
                        duration: groupSpring.interval
                    }
                }
            }

            DropArea {
                id: rowDrop

                onEntered: function (event) {
                    const drag = event.source as TraceDragProxy;
                    if (!drag) {
                        event.accepted = false;
                        return;
                    }
                    const from = drag.origin === sideList.sources ? sideList.sources.indexOf(drag.source.uuid) : -1;
                    if (dragArea.groupRow) {
                        if (from !== dragArea.index)
                            groupSpring.restart();
                    } else if (from >= 0) {
                        sideList.sources.move(from, dragArea.index);
                    }
                }
                onExited: groupSpring.stop()
                onDropped: function (event) {
                    groupSpring.stop();
                    const drag = event.source as TraceDragProxy;
                    if (!drag) {
                        event.accepted = false;
                        return;
                    }
                    if (dragArea.localGroupRow) {
                        if (drag.origin !== sideList.sources || sideList.sources.indexOf(drag.source.uuid) !== dragArea.index)
                            sideList.moveDraggedTo(drag, sideList.sources.groupList(dragArea.index));
                    } else {
                        sideList.moveDraggedTo(drag, sideList.sources);
                    }
                }

                anchors {
                    fill: parent
                    margins: 0
                }
            }
        }
    }
    ScrollIndicator.vertical: ScrollIndicator {
    }
    highlight: Item {
        z: 2
        visible: sideList.sources && sideList.sources.selectedIndex >= 0

        // The ListView sizes the highlight to the row; only the frame extends past it.
        Rectangle {
            border.color: sideList.sources ? sideList.sources.highlightColor : "transparent"
            border.width: Design.Theme.borderWidthHairline
            color: "transparent"

            anchors {
                fill: parent
                topMargin: -Design.Theme.spacingTiny
                bottomMargin: -Design.Theme.spacingTiny
            }
        }
    }

    onSourcesChanged: selectedTraceIds = []
    onCurrentIndexChanged: {
        if (sideList.sources)
            sideList.sources.selectedIndex = currentIndex;
    }

    Connections {
        function onPostItemRemoved() {
            sideList.pruneSelection();
        }

        function onTraceMetadataChanged() {
            ++sideList.metadataRevision;
        }

        target: sideList.sources
    }

    DropArea {
        objectName: "analysisTraceListDrop"
        parent: sideList
        anchors.fill: parent
        z: -1

        onEntered: function (event) {
            if (!(event.source as TraceDragProxy))
                event.accepted = false;
        }
        onDropped: function (event) {
            const drag = event.source as TraceDragProxy;
            if (drag)
                sideList.moveDraggedTo(drag, sideList.sources);
            else
                event.accepted = false;
        }
    }

    Item {
        id: fakeTraget

        signal selectedChanged
    }

    Connections {
        function onSelectedChanged() {
            sideList.currentIndex = sideList.sources.selectedIndex;
        }

        target: sideList.sources ? sideList.sources : fakeTraget
    }

    Menu.ActionShortcut {
        actionId: "analysis.refreshTraces"
        enabled: sideList.analysisActive

        onActivated: {
            sourceModel.layoutChanged();
        }
    }

    Design.ConfirmationDialog {
        id: deleteTraceConfirmation

        property var target: null

        function openFor(trace: var): void {
            target = trace;
            title = qsTr("Delete \u201c%1\u201d?").arg(trace.source && trace.source.data ? (trace.source.data.name || "") : "");
            open();
        }

        objectName: "deleteAnalysisTraceConfirmation"
        confirmText: qsTr("Delete")
        destructive: true
        message: qsTr("The trace is removed from this group. Live inputs and other sources are not affected.")

        onAccepted: {
            if (deleteTraceConfirmation.target)
                deleteTraceConfirmation.target.removeSource();
            deleteTraceConfirmation.target = null;
        }
    }

    component TraceDragArea: MouseArea {
        required property sourceShared source
    }
}
