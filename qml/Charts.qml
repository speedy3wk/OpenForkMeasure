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
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import OpenForkMeasure
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Design as Design

Item {
    id: chartsLayout
    objectName: "analysisCharts"
    required property Elements.PropertiesBar propertiesBar
    property alias viewState: analysisViewState
    readonly property int count: analysisViewState.count
    property bool completed: false
    property bool rebuilding: false
    property var chartItems: ({})
    property var splitItems: ({})
    property var rootItem: null
    property string draggedChart: ""
    property string dropTarget: ""
    property string dropEdge: ""
    property bool draggingChart: false
    property real dragStartX: 0
    property real dragStartY: 0
    property real dragX: 0
    property real dragY: 0
    readonly property real minimumChartWidth: 220
    readonly property real minimumChartHeight: 150
    readonly property real handleSize: 7

    AnalysisViewLayout {
        id: analysisViewState
        objectName: "analysisViewState"
        settings: ApplicationSettings
        sources: Sources
        onStructureChanged: if (chartsLayout.completed) chartsLayout.renderLayout()
        onAboutToReplaceLayout: chartsLayout.discardCharts()
        onLastErrorChanged: {
            if (lastError) {
                const error = lastError;
                Qt.callLater(function() { Notifier.showError(error); });
            }
        }
    }

    Timer {
        id: sizeTimer
        interval: 250
        onTriggered: chartsLayout.saveRatios()
    }

    Component.onCompleted: {
        completed = true;
        renderLayout();
    }

    function minimumWidthFor(node) {
        if (node.kind === "chart")
            return minimumChartWidth;
        const first = minimumWidthFor(node.first);
        const second = minimumWidthFor(node.second);
        return node.orientation === "horizontal" ? first + second + handleSize : Math.max(first, second);
    }

    function minimumHeightFor(node) {
        if (node.kind === "chart")
            return minimumChartHeight;
        const first = minimumHeightFor(node.first);
        const second = minimumHeightFor(node.second);
        return node.orientation === "vertical" ? first + second + handleSize : Math.max(first, second);
    }

    function leafCount(node) {
        return node.kind === "chart" ? 1 : leafCount(node.first) + leafCount(node.second);
    }

    // A SplitView keeps reparented items in its content model and keeps laying
    // them out, so charts must be taken out of the old splits before reuse.
    function detachChartsFromSplits(): void {
        const charts = Object.values(chartItems);
        for (const id of Object.keys(splitItems)) {
            const split = splitItems[id] as SplitView;
            for (let index = split.count - 1; index >= 0; --index) {
                if (charts.indexOf(split.itemAt(index)) >= 0)
                    split.takeItem(index);
            }
        }
    }

    function renderLayout() {
        rebuilding = true;
        sizeTimer.stop();
        const activeIds = analysisViewState.chartIds();
        const previous = chartItems;
        const retained = {};
        detachChartsFromSplits();
        for (const id of Object.keys(previous)) {
            const item = previous[id];
            item.anchors.fill = undefined;
            item.parent = parking;
            if (activeIds.indexOf(id) >= 0) {
                retained[id] = item;
            } else {
                if (item.ownsProperties(chartsLayout.propertiesBar.currentObject))
                    chartsLayout.propertiesBar.reset();
                item.destroy();
            }
        }
        for (const id of Object.keys(splitItems))
            splitItems[id].ready = false;
        if (rootItem && rootItem.isAnalysisSplit)
            rootItem.destroy();
        chartItems = retained;
        splitItems = ({});
        rootItem = createNode(analysisViewState.layout, canvas);
        if (rootItem)
            rootItem.anchors.fill = canvas;
        rebuilding = false;
    }

    function discardCharts() {
        sizeTimer.stop();
        chartsLayout.propertiesBar.reset();
        detachChartsFromSplits();
        for (const id of Object.keys(chartItems)) {
            chartItems[id].anchors.fill = undefined;
            chartItems[id].parent = parking;
            chartItems[id].destroy();
        }
        chartItems = ({});
    }

    function createNode(node, parentItem) {
        if (node.kind === "chart") {
            let panel = chartItems[node.id];
            if (!panel) {
                panel = chartComponent.createObject(parking, {
                    chartId: node.id,
                    workspace: chartsLayout,
                    propertiesBar: chartsLayout.propertiesBar
                });
                if (!panel) {
                    Notifier.showError(qsTr("Could not create an analysis chart."));
                    return null;
                }
                chartItems[node.id] = panel;
            }
            panel.parent = parentItem;
            return panel;
        }
        const split = splitComponent.createObject(parentItem, {
            splitId: node.id,
            orientation: node.orientation === "horizontal" ? Qt.Horizontal : Qt.Vertical,
            currentRatio: node.ratio,
            nodeData: node
        });
        if (!split) {
            Notifier.showError(qsTr("Could not create an analysis split."));
            return null;
        }
        splitItems[node.id] = split;
        split.firstItem = createNode(node.first, split);
        split.secondItem = createNode(node.second, split);
        if (!split.firstItem || !split.secondItem)
            return split;
        split.firstItem.SplitView.minimumWidth = minimumWidthFor(node.first);
        split.firstItem.SplitView.minimumHeight = minimumHeightFor(node.first);
        split.firstItem.SplitView.fillWidth = false;
        split.firstItem.SplitView.fillHeight = false;
        split.secondItem.SplitView.minimumWidth = minimumWidthFor(node.second);
        split.secondItem.SplitView.minimumHeight = minimumHeightFor(node.second);
        split.secondItem.SplitView.fillWidth = split.orientation === Qt.Horizontal;
        split.secondItem.SplitView.fillHeight = split.orientation === Qt.Vertical;
        Qt.callLater(function() { chartsLayout.initializeSplit(split); });
        return split;
    }

    // Parent geometry can settle after creation, so reapply the ratio as it changes.
    function initializeSplit(split) {
        if (!split || split.resizing || split.userResizePending || !split.firstItem || !split.secondItem)
            return;
        const size = split.orientation === Qt.Horizontal ? split.width : split.height;
        if (size <= handleSize)
            return;
        if (split.orientation === Qt.Horizontal)
            split.firstItem.SplitView.preferredWidth = Math.max(1, (size - handleSize) * split.currentRatio);
        else
            split.firstItem.SplitView.preferredHeight = Math.max(1, (size - handleSize) * split.currentRatio);
        split.ready = true;
    }

    function recordSplitSize(split) {
        if (!split.ready || !split.firstItem || !split.secondItem)
            return;
        const first = split.orientation === Qt.Horizontal ? split.firstItem.width : split.firstItem.height;
        const second = split.orientation === Qt.Horizontal ? split.secondItem.width : split.secondItem.height;
        if (first > 0 && second > 0) {
            split.currentRatio = first / (first + second);
            requestSizeSave();
        }
    }

    function requestSizeSave() {
        if (completed && !rebuilding)
            sizeTimer.restart();
    }

    function saveRatios() {
        const ratios = {};
        for (const id of Object.keys(splitItems)) {
            const split = splitItems[id];
            if (!split.ready || !split.firstItem || !split.secondItem)
                continue;
            ratios[id] = split.currentRatio;
            if (split.userResizePending && !split.resizing) {
                split.userResizePending = false;
                initializeSplit(split);
            }
        }
        return analysisViewState.setRatios(ratios);
    }

    function flushLayout() {
        sizeTimer.stop();
        return saveRatios();
    }

    function autoHeight() {
        const ratios = {};
        for (const id of Object.keys(splitItems)) {
            const split = splitItems[id];
            const node = split.nodeData;
            const ratio = leafCount(node.first) / leafCount(node);
            ratios[id] = ratio;
            split.userResizePending = split.resizing;
            split.currentRatio = ratio;
            initializeSplit(split);
        }
        analysisViewState.setRatios(ratios);
    }

    function splitChart(id, direction) {
        if (saveRatios())
            analysisViewState.splitChart(id, direction);
    }

    function removeChart(id) {
        if (saveRatios())
            analysisViewState.removeChart(id);
    }

    function quickLayout(count) {
        if (saveRatios())
            analysisViewState.quickLayout(count);
    }

    function preparePreset() {
        sizeTimer.stop();
        if (!saveRatios())
            return false;
        for (const id of Object.keys(chartItems)) {
            if (!chartItems[id].persist()) {
                Notifier.showError(qsTr("The analysis chart is not ready to save."));
                return false;
            }
        }
        return true;
    }

    function savePreset(name) {
        return preparePreset() && analysisViewState.savePreset(name);
    }

    function updatePreset(id) {
        return preparePreset() && analysisViewState.updatePreset(id);
    }

    // Preset accessors. SideBar drives the preset menu through these instead of
    // reaching into viewState, whose type the compiler cannot trust.
    readonly property var presets: analysisViewState.presets
    readonly property string currentPresetId: analysisViewState.currentPresetId

    function renamePreset(id: string, name: string): bool {
        return analysisViewState.renamePreset(id, name);
    }

    function deletePreset(id: string): bool {
        return analysisViewState.deletePreset(id);
    }

    function applyPreset(id: string): bool {
        return analysisViewState.applyPreset(id);
    }

    function clearPresetSelection(): void {
        analysisViewState.clearPresetSelection();
    }

    function beginChartDrag(id, x, y) {
        draggedChart = id;
        dragStartX = x;
        dragStartY = y;
        dragX = x;
        dragY = y;
        draggingChart = false;
    }

    function updateChartDrag(x, y) {
        if (!draggedChart)
            return;
        dragX = x;
        dragY = y;
        if (!draggingChart && Math.hypot(x - dragStartX, y - dragStartY) < 8)
            return;
        draggingChart = true;
        dropTarget = "";
        dropEdge = "";
        for (const id of Object.keys(chartItems)) {
            if (id === draggedChart)
                continue;
            const item = chartItems[id];
            const point = item.mapFromItem(chartsLayout, x, y);
            if (point.x < 0 || point.y < 0 || point.x >= item.width || point.y >= item.height)
                continue;
            const px = point.x / item.width;
            const py = point.y / item.height;
            dropTarget = id;
            if (px > 0.3 && px < 0.7 && py > 0.3 && py < 0.7) {
                dropEdge = "center";
            } else {
                const distances = [px, 1 - px, py, 1 - py];
                dropEdge = ["left", "right", "top", "bottom"][distances.indexOf(Math.min(...distances))];
            }
            break;
        }
    }

    function endChartDrag(x: real, y: real): void {
        updateChartDrag(x, y);
        const source = draggedChart;
        const target = dropTarget;
        const edge = dropEdge;
        const moved = draggingChart;
        cancelChartDrag();
        if (moved && target && saveRatios())
            analysisViewState.moveChart(source, target, edge);
    }

    function cancelChartDrag() {
        draggedChart = "";
        dropTarget = "";
        dropEdge = "";
        draggingChart = false;
    }

    Flickable {
        id: scroll
        anchors.fill: parent
        clip: true
        contentWidth: Math.max(width, chartsLayout.minimumWidthFor(analysisViewState.layout))
        contentHeight: Math.max(height, chartsLayout.minimumHeightFor(analysisViewState.layout))
        interactive: contentWidth > width || contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        Item {
            id: canvas
            width: scroll.contentWidth
            height: scroll.contentHeight
        }
    }

    Item {
        id: parking
        visible: false
    }

    Rectangle {
        visible: chartsLayout.draggingChart
        x: Math.max(0, Math.min(chartsLayout.width - width, chartsLayout.dragX + 12))
        y: Math.max(0, Math.min(chartsLayout.height - height, chartsLayout.dragY + 12))
        z: 100
        width: dragLabel.implicitWidth + 24
        height: 32
        radius: Design.Theme.radiusMedium
        color: Design.Theme.raised
        border.color: Design.Theme.accent
        Design.Label {
            id: dragLabel
            anchors.centerIn: parent
            text: qsTr("Move chart")
        }
    }

    Component {
        id: chartComponent
        AnalysisChart {}
    }

    Component {
        id: splitComponent
        SplitView {
            id: split
            objectName: "analysisSplit-" + splitId
            readonly property bool isAnalysisSplit: true
            property string splitId: ""
            property real currentRatio: 0.5
            property var nodeData
            property var firstItem: null
            property var secondItem: null
            property bool ready: false
            // The final layout update can arrive after the handle is released.
            property bool userResizePending: false
            onWidthChanged: {
                if (orientation === Qt.Horizontal) chartsLayout.initializeSplit(split);
            }
            onHeightChanged: {
                if (orientation === Qt.Vertical) chartsLayout.initializeSplit(split);
            }
            onResizingChanged: {
                if (resizing)
                    userResizePending = true;
                else if (userResizePending)
                    chartsLayout.recordSplitSize(split);
            }
            Connections {
                target: split.firstItem
                function onWidthChanged() {
                    if (split.userResizePending && split.orientation === Qt.Horizontal)
                        chartsLayout.recordSplitSize(split);
                }
                function onHeightChanged() {
                    if (split.userResizePending && split.orientation === Qt.Vertical)
                        chartsLayout.recordSplitSize(split);
                }
            }
            Connections {
                target: split.secondItem
                function onWidthChanged() {
                    if (split.userResizePending && split.orientation === Qt.Horizontal)
                        chartsLayout.recordSplitSize(split);
                }
                function onHeightChanged() {
                    if (split.userResizePending && split.orientation === Qt.Vertical)
                        chartsLayout.recordSplitSize(split);
                }
            }
            handle: Elements.ResizeHandle {
                vertical: split.orientation === Qt.Horizontal
            }
        }
    }
}
