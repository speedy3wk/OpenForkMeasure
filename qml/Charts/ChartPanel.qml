pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure

Item {
    id: panel

    required property Elements.PropertiesBar propertiesBar
    property string chartId: ""
    required property ChartLayout workspace
    property string initialType: "Spectrum"
    property Settings viewSettings: null
    property bool selectionReady: false
    readonly property VariableChart variableChart: view.variableChart
    readonly property bool liveSpectral: workspace.fixedSourceId.length > 0 && workspace.spectralTypes.includes(view.type)

    function ownsProperties(object: var): bool {
        return view.ownsProperties(object);
    }

    function saveSelection(): void {
        if (selectionReady && viewSettings && variableChart.plot && !workspace.fixedSourceId)
            viewSettings.setValue("selectedSources", JSON.stringify(variableChart.selectedSourceIds()));
    }

    function persist(): bool {
        if (!viewSettings || !selectionReady)
            return false;
        variableChart.persistPlotSettings();
        saveSelection();
        return true;
    }

    function configureTimeline(): void {
        if (!panel.workspace.fixedSourceId || !panel.variableChart || !panel.variableChart.plot)
            return;
        if (panel.liveSpectral) {
            const live = panel.workspace.liveSourceId;
            panel.variableChart.setSelectedSourceIds(live ? [live] : []);
            return;
        }
        const plot = panel.variableChart.plot as TimelinePlot;
        panel.variableChart.setSelectedSourceIds([panel.workspace.fixedSourceId]);
        if (plot) {
            plot.setHomeViewport(panel.workspace.rangeStart, panel.workspace.rangeEnd);
            if (panel.workspace.viewEnd > panel.workspace.viewStart)
                plot.setViewport(panel.workspace.viewStart, panel.workspace.viewEnd);
            plot.locationCorrection = panel.workspace.locationCorrection;
            plot.rules = panel.workspace.scopedRules;
            plot.unavailableReason = panel.workspace.unavailableReason;
        }
    }

    // Reports a range the user panned or zoomed to; the range this panel applied itself is no edit.
    function reportViewport(): void {
        const plot = panel.variableChart.plot as TimelinePlot;
        const from = panel.workspace.viewStart;
        const to = panel.workspace.viewEnd;
        if (!plot || !(to > from) || !(plot.xmax > plot.xmin))
            return;
        const tolerance = Math.max(0.01, (to - from) * 1e-3);
        if (Math.abs(plot.xmin - from) > tolerance || Math.abs(plot.xmax - to) > tolerance)
            panel.workspace.viewportEdited(plot.xmin, plot.xmax);
    }

    // Shows the workspace's linked cursor on this timeline unless the mouse is over it.
    function syncCursor(): void {
        const plot = panel.variableChart.plot as TimelinePlot;
        if (plot && isNaN(view.hoverSeconds))
            plot.setCursorSeconds(panel.workspace.cursorSeconds);
    }

    objectName: "analysisChart-" + chartId

    // Scoped settings attach once per chart panel and remain owned by the view.
    Component.onCompleted: {
        viewSettings = workspace.settings.getScopedGroup(workspace.settingsPrefix + "/charts/" + chartId, panel);
        if (!viewSettings) {
            Notifier.showError(qsTr("Could not create analysis chart settings."));
            return;
        }
        view.settings = viewSettings;
        Qt.callLater(function () {
            if (!panel || !panel.viewSettings)
                return;
            const saved = panel.viewSettings.value("selectedSources", "");
            if (saved && panel.variableChart.plot && !panel.workspace.fixedSourceId) {
                let ids;
                try {
                    ids = JSON.parse(saved);
                } catch (error) {
                    Notifier.showError(qsTr("The saved chart trace selection is invalid."));
                    return;
                }
                if (!Array.isArray(ids) || !panel.variableChart.setSelectedSourceIds(ids)) {
                    Notifier.showError(qsTr("The saved chart trace selection is invalid."));
                    return;
                }
            }
            panel.selectionReady = true;
            panel.configureTimeline();
            panel.saveSelection();
        });
    }

    Chart {
        id: view

        propertiesBar: panel.propertiesBar
        equalizerComponent: panel.workspace.equalizerComponent
        calculatorComponent: panel.workspace.calculatorComponent
        sourceList: panel.liveSpectral ? panel.workspace.liveSourceList : panel.workspace.sourceList
        numericSourceList: panel.workspace.sourceList
        sourceId: panel.workspace.fixedSourceId
        chartTypes: panel.workspace.chartTypes
        measurementsMode: panel.workspace.measurementsMode
        historyMode: panel.workspace.history
        rules: panel.workspace.scopedRules
        profileName: panel.workspace.profileName
        anchors.fill: parent
        type: {
            const saved = panel.viewSettings ? panel.viewSettings.value("type", panel.initialType) : panel.initialType;
            return panel.workspace.chartTypes.includes(saved) ? saved : panel.workspace.chartTypes[0];
        }

        onTypeChanged: {
            if (panel.viewSettings) {
                panel.viewSettings.setValue("type", type);
                if (type === "Numeric")
                    panel.viewSettings.setValue("selectedSources", "[]");
            }
            Qt.callLater(panel.configureTimeline);
        }
        onVariableChartChanged: panel.configureTimeline()
    }

    Connections {
        function onHoverSecondsChanged(): void {
            panel.workspace.cursorHovered(view.hoverSeconds);
        }

        target: view
    }

    Connections {
        function onSelectedChanged(): void {
            panel.saveSelection();
        }

        function onXminChanged(): void {
            Qt.callLater(panel.reportViewport);
        }

        function onXmaxChanged(): void {
            Qt.callLater(panel.reportViewport);
        }

        target: panel.variableChart.plot
    }

    Connections {
        function onRangeStartChanged(): void {
            panel.configureTimeline();
        }

        function onRangeEndChanged(): void {
            panel.configureTimeline();
        }

        function onCursorSecondsChanged(): void {
            panel.syncCursor();
        }

        function onViewStartChanged(): void {
            panel.configureTimeline();
        }

        function onViewEndChanged(): void {
            panel.configureTimeline();
        }

        function onLocationCorrectionChanged(): void {
            panel.configureTimeline();
        }

        function onScopedRulesChanged(): void {
            panel.configureTimeline();
        }

        function onUnavailableReasonChanged(): void {
            panel.configureTimeline();
        }

        function onFixedSourceIdChanged(): void {
            panel.configureTimeline();
        }

        function onLiveSourceIdChanged(): void {
            panel.configureTimeline();
        }

        target: panel.workspace
    }

    DropArea {
        id: traceDrop

        objectName: "analysisChartTraceDrop-" + panel.chartId
        anchors.fill: parent
        z: 4
        enabled: view.type !== "Numeric" && !panel.workspace.fixedSourceId

        onEntered: function (event) {
            if (!(event.source as Elements.TraceDragProxy))
                event.accepted = false;
        }
        onDropped: function (event) {
            const drag = event.source as Elements.TraceDragProxy;
            if (!drag || !panel.variableChart.showSource(drag.source))
                event.accepted = false;
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: traceDrop.containsDrag
        z: 5
        color: "transparent"
        border.color: Design.Theme.accent
        border.width: Design.Theme.borderWidthEmphasis
    }

    Rectangle {
        anchors.fill: parent
        visible: panel.workspace && panel.workspace.dropTarget === panel.chartId
        z: 5
        color: "transparent"
        border.color: Design.Theme.accent
        border.width: Design.Theme.borderWidthEmphasis

        Rectangle {
            readonly property string edge: panel.workspace ? panel.workspace.dropEdge : ""

            x: edge === "right" ? parent.width / 2 : 0
            y: edge === "bottom" ? parent.height / 2 : 0
            width: edge === "left" || edge === "right" ? parent.width / 2 : parent.width
            height: edge === "top" || edge === "bottom" ? parent.height / 2 : parent.height
            color: Design.Theme.accent
            opacity: 0.18
        }
    }

    Row {
        anchors.top: parent.top
        anchors.left: parent.left
        z: 10
        spacing: 0

        // One control, two gestures: a click opens the chart menu, a drag
        // rearranges the chart. The press only starts a drag once the pointer
        // actually moves, so a plain click stays a click.
        Design.ToolButton {
            id: chartActions

            objectName: "analysisChartActions-" + panel.chartId
            width: Design.Theme.chartActionButtonSize
            height: Design.Theme.chartActionButtonSize
            text: "\u2630"
            font.pointSize: Design.Theme.fontSizeLarge
            Accessible.name: qsTr("Chart menu and drag handle")
            Accessible.description: qsTr("Click for chart actions, drag to rearrange")

            background: Rectangle {
                radius: Design.Theme.radiusMedium
                color: chartActions.down || chartActions.hovered ? Design.Theme.hover : Design.Theme.surface
                border.color: chartActions.activeFocus ? Design.Theme.accent : Design.Theme.border
            }

            MouseArea {
                id: dragHandle

                // Set once the pointer leaves the click slop, so releasing a
                // drag does not also open the menu.
                property bool dragged: false

                objectName: "analysisChartDrag-" + panel.chartId
                anchors.fill: parent
                hoverEnabled: true
                // Scrolling views around the layout must not take over the drag.
                preventStealing: true
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                Design.ToolTip.visible: containsMouse && !pressed
                Design.ToolTip.text: qsTr("Click for chart actions, drag to rearrange")

                onPressed: function (mouse) {
                    dragged = false;
                    chartMenu.openerPressed();
                    const point = mapToItem(panel.workspace, mouse.x, mouse.y);
                    panel.workspace.beginChartDrag(panel.chartId, point.x, point.y);
                }
                onPositionChanged: function (mouse) {
                    if (!pressed)
                        return;
                    const point = mapToItem(panel.workspace, mouse.x, mouse.y);
                    panel.workspace.updateChartDrag(point.x, point.y);
                    if (panel.workspace.draggingChart)
                        dragged = true;
                }
                onReleased: function (mouse) {
                    const point = mapToItem(panel.workspace, mouse.x, mouse.y);
                    panel.workspace.endChartDrag(point.x, point.y);
                }
                onCanceled: panel.workspace.cancelChartDrag()
                onClicked: {
                    if (!dragged)
                        chartMenu.toggleFromOpener();
                }
            }

            Design.Menu {
                id: chartMenu

                objectName: "analysisChartMenu-" + panel.chartId
                parent: Overlay.overlay

                onOpened: {
                    const x = chartActions.mapToItem(Overlay.overlay, 0, 0).x;
                    const y = chartActions.mapToItem(Overlay.overlay, 0, chartActions.height).y;
                    chartMenu.x = Math.min(Math.max(x, 0), Overlay.overlay.width - chartMenu.implicitWidth);
                    chartMenu.y = Math.min(Math.max(y, 0), Overlay.overlay.height - chartMenu.implicitHeight);
                }

                Design.MenuItem {
                    text: qsTr("Add chart right")

                    onTriggered: panel.workspace.splitChart(panel.chartId, "right")
                }

                Design.MenuItem {
                    text: qsTr("Add chart below")

                    onTriggered: panel.workspace.splitChart(panel.chartId, "below")
                }

                Design.MenuSeparator {
                    visible: view.supportsKeyboard
                    height: visible ? implicitHeight : 0
                }

                Design.MenuItem {
                    objectName: "analysisPianoSettingsAction-" + panel.chartId
                    text: qsTr("Piano keyboard…")
                    visible: view.supportsKeyboard
                    height: visible ? implicitHeight : 0

                    onTriggered: pianoSettingsPopup.open()
                }

                Design.MenuSeparator {
                }

                Design.MenuItem {
                    text: qsTr("Remove chart")
                    enabled: panel.workspace.count > 1

                    onTriggered: panel.workspace.removeChart(panel.chartId)
                }
            }

            Design.Popup {
                id: pianoSettingsPopup

                objectName: "analysisPianoSettingsPopup-" + panel.chartId
                parent: Overlay.overlay
                width: 260
                padding: 12
                focus: true
                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

                background: Rectangle {
                    radius: Design.Theme.radius
                    color: Design.Theme.raised
                    border.color: Design.Theme.border
                }
                contentItem: Elements.PianoKeyboardSettings {
                    objectName: "pianoKeyboardSettings"
                    chart: panel.variableChart
                }

                onOpened: {
                    const x = chartActions.mapToItem(Overlay.overlay, 0, 0).x;
                    const y = chartActions.mapToItem(Overlay.overlay, 0, chartActions.height).y;
                    pianoSettingsPopup.x = Math.min(Math.max(x, 0), Overlay.overlay.width - pianoSettingsPopup.width);
                    pianoSettingsPopup.y = Math.min(Math.max(y, 0), Overlay.overlay.height - pianoSettingsPopup.implicitHeight);
                }
            }
        }
    }

    Connections {
        function onSupportsKeyboardChanged() {
            if (!view.supportsKeyboard)
                pianoSettingsPopup.close();
        }

        target: view
    }

    Item {
        anchors.fill: parent
        visible: view.type === "Timeline"

        ListView {
            id: markerList

            anchors.fill: parent
            model: panel.workspace.eventMarkers
            orientation: ListView.Horizontal
            interactive: false
            cacheBuffer: Math.max(width * 2, 1000)

            delegate: Item {
                id: marker

                required property var modelData
                required property int index
                readonly property real seconds: Number(modelData.seconds)
                readonly property real position: {
                    const plot = panel.variableChart.plot;
                    if (!plot || plot.width <= 0 || seconds < plot.xmin || seconds > plot.xmax)
                        return -1;
                    return plot.v2x(seconds);
                }
                readonly property string kindText: {
                    switch (String(modelData.kind)) {
                    case "clip":
                        return qsTr("Event clip");
                    case "clipping":
                        return qsTr("Clipping");
                    case "annotation":
                        return qsTr("Note");
                    default:
                        return qsTr("Event");
                    }
                }

                width: 1
                height: markerList.height

                Rectangle {
                    id: markerLine

                    objectName: "measurementEventMarker"
                    x: marker.position - marker.index - width / 2
                    y: 40
                    width: markerArea.containsMouse ? 5 : 3
                    height: marker.height - 60
                    visible: marker.position >= 0
                    color: Design.Theme.warning
                    opacity: markerArea.containsMouse ? 1 : 0.7

                    MouseArea {
                        id: markerArea

                        anchors.fill: parent
                        anchors.margins: -5
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        Design.ToolTip.visible: containsMouse
                        Design.ToolTip.text: {
                            const plot = panel.variableChart.plot as TimelinePlot;
                            return marker.kindText + (plot ? " · " + plot.timeText(marker.seconds) : "");
                        }

                        onClicked: panel.workspace.eventRequested(marker.modelData)
                    }
                }
            }
        }

        Design.Label {
            objectName: "timelineUnavailable"
            anchors.fill: parent
            visible: panel.workspace.unavailableReason.length > 0
            text: panel.workspace.unavailableReason
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            Accessible.role: Accessible.AlertMessage
        }
    }
}
