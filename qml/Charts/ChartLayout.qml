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
import QtQuick.Controls.Basic
import OpenForkMeasure
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Design as Design

Item {
    id: chartsLayout

    required property Elements.PropertiesBar propertiesBar
    final property Settings settings: ApplicationSettings
    final property string settingsPrefix: "analysis"
    final property SourceList sourceList: Sources
    final property sourceShared fixedSource
    final readonly property bool hasFixedSource: chartsLayout.fixedSource.data !== null
    // Spectral charts of a measurement view draw this live source from the shared list.
    final property SourceList liveSourceList: Sources
    final property AbstractSource liveSource: null
    final readonly property list<string> spectralTypes: ["Spectrum", "Spectrogram"]
    final property list<string> chartTypes: ["Spectrum", "Magnitude", "Phase", "Impulse", "Step", "Coherence", "Group Delay", "Phase Delay", "Spectrogram", "Level", "Timeline", "Numeric", "Crest Factor", "Nyquist"]
    property list<string> initialTypes: ["Spectrum"]
    // Built-in layouts for this scope; the first is the first-start and reset layout.
    property var factoryPresets: []
    // Chart type availability is the area capability source for Numeric tiles.
    final readonly property int meterCapabilities: chartsLayout.chartTypes.includes("Magnitude") ? MeterPlot.FullAnalysis : 0
    // The charts show a verified recording rather than a live source.
    property bool history: false
    property list<profileRule> rules: []
    property string profileName: ""
    // Settings scope the rules belong to. Charts receive them only while it
    // matches, so a scope switch never marks the other scope's tiles.
    property string rulesScope: ""
    readonly property bool rulesMatchScope: rulesScope === "" || rulesScope === settingsPrefix
    readonly property list<profileRule> scopedRules: rulesMatchScope ? rules : []
    property Component equalizerComponent: null
    property Component calculatorComponent: null
    final property real rangeStart: 0
    final property real rangeEnd: 1
    // The range a timeline shows inside its home range; NaN shows the home range.
    final property real viewStart: NaN
    final property real viewEnd: NaN
    // Linked cursor of the timelines in seconds: set by the owner to show it, reported back while
    // the mouse is over a timeline (NaN when it leaves).
    final property real cursorSeconds: NaN
    final property locationCorrection locationCorrection: ({})
    final property string unavailableReason: ""
    property var eventMarkers: []
    property alias viewState: analysisViewState
    readonly property int count: analysisViewState.count
    property bool completed: false
    property bool rebuilding: false
    property var chartItems: ({})
    property var splitItems: ({})
    property var cornerItems: ({})
    property var activeCornerItem: null
    property real cornerStartX: 0
    property real cornerStartY: 0
    property real cornerStartWidth: 0
    property real cornerStartHeight: 0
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

    // Preset accessors. SideBar drives the preset menu through these instead of
    // reaching into viewState, whose type the compiler cannot trust.
    readonly property var presets: analysisViewState.presets
    // Layout-wide values saved with the layout and its presets, such as the History navigator height.
    readonly property var layoutOptions: analysisViewState.options
    readonly property string currentPresetId: analysisViewState.currentPresetId

    // A timeline's shown range was changed by panning or zooming it.
    signal viewportEdited(real fromSeconds, real toSeconds)
    signal cursorHovered(real seconds)
    signal eventRequested(var marker)

    function initializeLayout(): void {
        const key = chartsLayout.settingsPrefix + "/initialized";
        if (chartsLayout.settings.value(key, false))
            return;
        chartsLayout.settings.setValue(key, true);
        if (chartsLayout.factoryPresets.length === 0 && chartsLayout.initialTypes.length > 1)
            analysisViewState.quickLayout(chartsLayout.initialTypes.length);
    }

    function minimumWidthFor(node: var): real {
        if (!node)
            return 0;
        if (node.kind === "chart")
            return minimumChartWidth;
        const first = minimumWidthFor(node.first);
        const second = minimumWidthFor(node.second);
        return node.orientation === "horizontal" ? first + second + handleSize : Math.max(first, second);
    }

    function minimumHeightFor(node: var): real {
        if (!node)
            return 0;
        if (node.kind === "chart")
            return minimumChartHeight;
        const first = minimumHeightFor(node.first);
        const second = minimumHeightFor(node.second);
        return node.orientation === "vertical" ? first + second + handleSize : Math.max(first, second);
    }

    function leafCount(node: var): int {
        if (!node)
            return 0;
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

    function clearCorners(): void {
        activeCornerItem = null;
        for (const id of Object.keys(cornerItems))
            cornerItems[id].destroy();
        cornerItems = ({});
    }

    function renderLayout() {
        rebuilding = true;
        sizeTimer.stop();
        // Corners reference split ids that this rebuild invalidates.
        clearCorners();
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
        cornerTimer.restart();
    }

    function discardCharts() {
        sizeTimer.stop();
        chartsLayout.propertiesBar.reset();
        detachChartsFromSplits();
        clearCorners();
        for (const id of Object.keys(chartItems)) {
            chartItems[id].anchors.fill = undefined;
            chartItems[id].parent = parking;
            chartItems[id].destroy();
        }
        chartItems = ({});
    }

    function createNode(node: var, parentItem: Item): Item {
        if (!node)
            return null;
        if (node.kind === "chart") {
            let panel = chartItems[node.id];
            if (!panel) {
                panel = chartComponent.createObject(parking, {
                    chartId: node.id,
                    initialType: chartsLayout.initialTypes[Math.min(activeChartIndex(node.id), chartsLayout.initialTypes.length - 1)],
                    workspace: chartsLayout,
                    propertiesBar: chartsLayout.propertiesBar
                });
                if (!panel) {
                    Notifier.showError(qsTr("Could not create an analysis chart."));
                    return null;
                }

                chartItems[node.id] = panel;
            }

            function activeChartIndex(id: string): int {
                return analysisViewState.chartIds().indexOf(id);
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
        Qt.callLater(function () {
            if (chartsLayout && split)
                chartsLayout.initializeSplit(split);
        });
        return split;
    }

    // Parent geometry can settle after creation, so reapply the ratio as it changes.
    function initializeSplit(split: var): void {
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

    function recordSplitSize(split: var): void {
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

    // Handle lines in canvas coordinates. A horizontal split draws a vertical
    // line, a vertical split a horizontal one; corners are their crossings.
    function handleSegments(): var {
        const segments = [];
        for (const id of Object.keys(splitItems)) {
            const split = splitItems[id];
            if (!split || !split.ready || !split.firstItem || !split.secondItem)
                continue;
            const horizontal = split.orientation === Qt.Horizontal;
            const origin = split.mapToItem(canvas, 0, 0);
            if (horizontal) {
                const x = origin.x + split.firstItem.width + handleSize / 2;
                segments.push({
                    splitId: id,
                    horizontal: true,
                    position: x,
                    from: origin.y,
                    to: origin.y + split.height
                });
            } else {
                const y = origin.y + split.firstItem.height + handleSize / 2;
                segments.push({
                    splitId: id,
                    horizontal: false,
                    position: y,
                    from: origin.x,
                    to: origin.x + split.width
                });
            }
        }
        return segments;
    }

    function cornerPoints(): var {
        const segments = handleSegments();
        const verticals = segments.filter(function (segment: var): bool {
            return segment.horizontal;
        });
        const horizontals = segments.filter(function (segment: var): bool {
            return !segment.horizontal;
        });
        const points = [];
        for (const vertical of verticals) {
            for (const horizontal of horizontals) {
                if (vertical.position < horizontal.from - handleSize || vertical.position > horizontal.to + handleSize || horizontal.position < vertical.from - handleSize || horizontal.position > vertical.to + handleSize)
                    continue;
                points.push({
                    horizontalId: vertical.splitId,
                    verticalId: horizontal.splitId,
                    x: vertical.position,
                    y: horizontal.position
                });
            }
        }
        return points;
    }

    // Reposition existing corners from live split geometry without recreating
    // them, so they track the handles while a drag is in progress.
    function positionCorners(): void {
        for (const point of cornerPoints()) {
            const corner = cornerItems[point.horizontalId + "|" + point.verticalId];
            if (!corner || corner === activeCornerItem)
                continue;
            corner.x = point.x - corner.width / 2;
            corner.y = point.y - corner.height / 2;
        }
    }

    function rebuildCorners(): void {
        // Never rebuild while a corner is being dragged: the active corner must
        // stay alive until its release handler has recorded both ratios.
        if (activeCornerItem)
            return;
        const points = cornerPoints();
        const retained = {};
        for (const point of points) {
            const key = point.horizontalId + "|" + point.verticalId;
            let corner = cornerItems[key];
            if (!corner) {
                corner = cornerComponent.createObject(canvas, {
                    objectName: "analysisCorner-" + point.horizontalId + "-" + point.verticalId,
                    horizontalSplitId: point.horizontalId,
                    verticalSplitId: point.verticalId
                });
                if (!corner) {
                    Notifier.showError(qsTr("Could not create an analysis resize corner."));
                    continue;
                }
                corner.dragStarted.connect(function (sceneX: real, sceneY: real): void {
                    chartsLayout.beginCornerDrag(corner, sceneX, sceneY);
                });
                corner.dragMoved.connect(function (sceneX: real, sceneY: real): void {
                    chartsLayout.updateCornerDrag(sceneX, sceneY);
                });
                corner.dragFinished.connect(function (): void {
                    chartsLayout.endCornerDrag();
                });
            }
            retained[key] = corner;
            corner.x = point.x - corner.width / 2;
            corner.y = point.y - corner.height / 2;
            corner.z = 10;
        }
        for (const key of Object.keys(cornerItems)) {
            if (!retained[key])
                cornerItems[key].destroy();
        }
        cornerItems = retained;
    }

    function cornerSplits(corner: Elements.CornerResizeHandle): var {
        return {
            horizontal: splitItems[corner.horizontalSplitId],
            vertical: splitItems[corner.verticalSplitId]
        };
    }

    function beginCornerDrag(corner: Elements.CornerResizeHandle, sceneX: real, sceneY: real): void {
        const splits = cornerSplits(corner);
        if (!splits.horizontal || !splits.vertical || !splits.horizontal.firstItem || !splits.vertical.firstItem)
            return;
        activeCornerItem = corner;
        cornerStartX = sceneX;
        cornerStartY = sceneY;
        cornerStartWidth = splits.horizontal.firstItem.width;
        cornerStartHeight = splits.vertical.firstItem.height;
        splits.horizontal.userResizePending = true;
        splits.vertical.userResizePending = true;
    }

    function updateCornerDrag(sceneX: real, sceneY: real): void {
        if (!activeCornerItem)
            return;
        const splits = cornerSplits(activeCornerItem);
        const horizontal = splits.horizontal;
        const vertical = splits.vertical;
        if (!horizontal || !vertical || !horizontal.firstItem || !vertical.firstItem)
            return;
        const horizontalSize = horizontal.width - handleSize;
        const verticalSize = vertical.height - handleSize;
        const horizontalMinimum = minimumWidthFor(horizontal.nodeData.first);
        const horizontalSecondMinimum = minimumWidthFor(horizontal.nodeData.second);
        const verticalMinimum = minimumHeightFor(vertical.nodeData.first);
        const verticalSecondMinimum = minimumHeightFor(vertical.nodeData.second);
        horizontal.firstItem.SplitView.preferredWidth = Math.max(horizontalMinimum, Math.min(horizontalSize - horizontalSecondMinimum, cornerStartWidth + (sceneX - cornerStartX)));
        vertical.firstItem.SplitView.preferredHeight = Math.max(verticalMinimum, Math.min(verticalSize - verticalSecondMinimum, cornerStartHeight + (sceneY - cornerStartY)));
        // The grip sits on the crossing, so it follows the pointer; the final
        // position is re-derived from real geometry when the drag ends.
        const point = canvas.mapFromItem(null, sceneX, sceneY);
        activeCornerItem.x = point.x - activeCornerItem.width / 2;
        activeCornerItem.y = point.y - activeCornerItem.height / 2;
        positionCorners();
    }

    function endCornerDrag(): void {
        if (!activeCornerItem)
            return;
        const splits = cornerSplits(activeCornerItem);
        activeCornerItem = null;
        if (splits.horizontal)
            recordSplitSize(splits.horizontal);
        if (splits.vertical)
            recordSplitSize(splits.vertical);
        // The corner is destroyed here, so never rebuild inside its own handler.
        cornerTimer.restart();
    }

    function saveRatios(): bool {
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

    function flushLayout(): bool {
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

    function splitChart(id: string, direction: string): void {
        if (saveRatios())
            analysisViewState.splitChart(id, direction);
    }

    function removeChart(id: string): void {
        if (saveRatios())
            analysisViewState.removeChart(id);
    }

    function quickLayout(count: int): void {
        if (saveRatios())
            analysisViewState.quickLayout(count);
    }

    function preparePreset(): bool {
        sizeTimer.stop();
        if (!saveRatios())
            return false;
        for (const id of Object.keys(chartItems)) {
            if (!chartItems[id].persist()) {
                Notifier.showError(qsTr("The chart is not ready to save."));
                return false;
            }
        }
        return true;
    }

    function savePreset(name: string): bool {
        return preparePreset() && analysisViewState.savePreset(name);
    }

    function updatePreset(id: string): bool {
        return preparePreset() && analysisViewState.updatePreset(id);
    }

    function setLayoutOption(key: string, value: var): bool {
        return analysisViewState.setOption(key, value);
    }

    function renamePreset(id: string, name: string): bool {
        return analysisViewState.renamePreset(id, name);
    }

    function deletePreset(id: string): bool {
        return analysisViewState.deletePreset(id);
    }

    function applyPreset(id: string): bool {
        // The current layout is kept as it is when another layout is selected.
        if (analysisViewState.currentPresetId.length === 0 && !preparePreset())
            return false;
        return analysisViewState.applyPreset(id);
    }

    function clearPresetSelection(): void {
        analysisViewState.clearPresetSelection();
    }

    function resetLayout(): bool {
        sizeTimer.stop();
        return analysisViewState.resetLayout();
    }

    function beginChartDrag(id: string, x: real, y: real): void {
        draggedChart = id;
        dragStartX = x;
        dragStartY = y;
        dragX = x;
        dragY = y;
        draggingChart = false;
    }

    function updateChartDrag(x: real, y: real): void {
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

    objectName: "analysisCharts"

    onWidthChanged: cornerTimer.restart()
    onHeightChanged: cornerTimer.restart()

    // Layout creation depends on completed child components and runs exactly once.
    Component.onCompleted: {
        initializeLayout();
        completed = true;
        renderLayout();
    }

    ViewLayout {
        id: analysisViewState

        objectName: "analysisViewState"
        settingsPrefix: chartsLayout.settingsPrefix
        fixedSources: chartsLayout.hasFixedSource
        factoryPresets: chartsLayout.factoryPresets
        settings: chartsLayout.settings
        sources: chartsLayout.sourceList

        onStructureChanged: {
            if (chartsLayout.completed) {
                chartsLayout.initializeLayout();
                chartsLayout.renderLayout();
            }
        }
        onAboutToReplaceLayout: chartsLayout.discardCharts()
        onLastErrorChanged: {
            if (lastError) {
                const error = lastError;
                Qt.callLater(function () {
                    Notifier.showError(error);
                });
            }
        }
    }

    Timer {
        id: sizeTimer

        interval: 250

        onTriggered: {
            chartsLayout.saveRatios();
            chartsLayout.rebuildCorners();
        }
    }

    Timer {
        id: cornerTimer

        interval: 120

        onTriggered: chartsLayout.rebuildCorners()
    }

    Flickable {
        id: scroll

        anchors.fill: parent
        clip: true
        contentWidth: Math.max(width, chartsLayout.minimumWidthFor(analysisViewState.layout))
        contentHeight: Math.max(height, chartsLayout.minimumHeightFor(analysisViewState.layout))
        interactive: contentWidth > width || contentHeight > height
        boundsBehavior: Flickable.StopAtBounds

        ScrollBar.horizontal: ScrollBar {
            policy: ScrollBar.AsNeeded
        }
        ScrollBar.vertical: ScrollBar {
            policy: ScrollBar.AsNeeded
        }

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

        ChartPanel {
        }
    }

    Component {
        id: cornerComponent

        Elements.CornerResizeHandle {
        }
    }

    Component {
        id: splitComponent

        Design.SplitView {
            id: split

            readonly property bool isAnalysisSplit: true
            property string splitId: ""
            property real currentRatio: 0.5
            property var nodeData
            property var firstItem: null
            property var secondItem: null
            property bool ready: false
            // The final layout update can arrive after the handle is released.
            property bool userResizePending: false

            objectName: "analysisSplit-" + splitId

            handle: Elements.ResizeHandle {
                vertical: split.orientation === Qt.Horizontal
            }

            onWidthChanged: {
                if (orientation === Qt.Horizontal)
                    chartsLayout.initializeSplit(split);
                chartsLayout.positionCorners();
            }
            onHeightChanged: {
                if (orientation === Qt.Vertical)
                    chartsLayout.initializeSplit(split);
                chartsLayout.positionCorners();
            }
            onResizingChanged: {
                if (resizing)
                    userResizePending = true;
                else if (userResizePending)
                    chartsLayout.recordSplitSize(split);
            }

            Connections {
                function onWidthChanged() {
                    if (split.userResizePending && split.orientation === Qt.Horizontal)
                        chartsLayout.recordSplitSize(split);
                }

                function onHeightChanged() {
                    if (split.userResizePending && split.orientation === Qt.Vertical)
                        chartsLayout.recordSplitSize(split);
                }

                target: split.firstItem
            }

            Connections {
                function onWidthChanged() {
                    if (split.userResizePending && split.orientation === Qt.Horizontal)
                        chartsLayout.recordSplitSize(split);
                }

                function onHeightChanged() {
                    if (split.userResizePending && split.orientation === Qt.Vertical)
                        chartsLayout.recordSplitSize(split);
                }

                target: split.secondItem
            }
        }
    }
}
