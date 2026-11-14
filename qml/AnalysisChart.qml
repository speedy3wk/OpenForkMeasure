import QtQuick
import QtQuick.Controls
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure

Item {
    id: panel
    objectName: "analysisChart-" + chartId
    required property Elements.PropertiesBar propertiesBar
    property string chartId: ""
    property var workspace
    property var viewSettings: null
    property bool selectionReady: false
    readonly property VariableChart variableChart: view.variableChart

    function ownsProperties(object: var): bool {
        return view.ownsProperties(object);
    }

    function saveSelection(): void {
        if (selectionReady && viewSettings && variableChart.plot)
            viewSettings.setValue("selectedSources", JSON.stringify(variableChart.selectedSourceIds()));
    }

    function persist(): bool {
        if (!viewSettings || !selectionReady)
            return false;
        variableChart.persistPlotSettings();
        saveSelection();
        return true;
    }

    Component.onCompleted: {
        viewSettings = ApplicationSettings.getScopedGroup("analysis/charts/" + chartId, panel);
        if (!viewSettings) {
            Notifier.showError(qsTr("Could not create analysis chart settings."));
            return;
        }
        view.settings = viewSettings;
        Qt.callLater(function() {
            if (!panel.viewSettings)
                return;
            const saved = panel.viewSettings.value("selectedSources", "");
            if (saved && panel.variableChart.plot) {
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
            panel.saveSelection();
        });
    }

    Chart {
        id: view
        propertiesBar: panel.propertiesBar
        anchors.fill: parent
        type: panel.viewSettings ? panel.viewSettings.value("type", "Spectrum") : "Spectrum"
        onTypeChanged: {
            if (panel.viewSettings) {
                panel.viewSettings.setValue("type", type);
                if (type === "Numeric")
                    panel.viewSettings.setValue("selectedSources", "[]");
            }
        }
    }

    Connections {
        target: panel.variableChart.plot
        function onSelectedChanged(): void { panel.saveSelection(); }
    }

    DropArea {
        id: traceDrop
        objectName: "analysisChartTraceDrop-" + panel.chartId
        anchors.fill: parent
        z: 4
        enabled: view.type !== "Numeric"
        onEntered: function(event) {
            if (!(event.source as Elements.TraceDragProxy))
                event.accepted = false;
        }
        onDropped: function(event) {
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

        Rectangle {
            width: 34
            height: 34
            radius: Design.Theme.radiusMedium
            color: dragHandle.containsMouse || dragHandle.pressed ? Design.Theme.hover : Design.Theme.surface
            border.color: Design.Theme.border

            Design.Label {
                anchors.centerIn: parent
                text: "\u2630"
                color: Design.Theme.secondary
            }
            MouseArea {
                id: dragHandle
                objectName: "analysisChartDrag-" + panel.chartId
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                Accessible.name: qsTr("Drag chart to rearrange")
                onPressed: function(mouse) {
                    const point = mapToItem(panel.workspace, mouse.x, mouse.y);
                    panel.workspace.beginChartDrag(panel.chartId, point.x, point.y);
                }
                onPositionChanged: function(mouse) {
                    if (pressed) {
                        const point = mapToItem(panel.workspace, mouse.x, mouse.y);
                        panel.workspace.updateChartDrag(point.x, point.y);
                    }
                }
                onReleased: function(mouse) {
                    const point = mapToItem(panel.workspace, mouse.x, mouse.y);
                    panel.workspace.endChartDrag(point.x, point.y);
                }
                onCanceled: panel.workspace.cancelChartDrag()
                ToolTip.visible: containsMouse && !pressed
                ToolTip.text: qsTr("Drag to rearrange charts")
            }
        }

        Design.ToolButton {
            id: chartActions
            objectName: "analysisChartActions-" + panel.chartId
            width: 34
            height: 34
            text: "⋯"
            font.pixelSize: Design.Theme.fontSizeTitle
            Accessible.name: qsTr("Chart actions")
            onClicked: chartMenu.open()
            background: Rectangle {
                radius: Design.Theme.radius
                color: chartActions.down || chartActions.hovered ? Design.Theme.hover : Design.Theme.background
                border.color: chartActions.activeFocus ? Design.Theme.accent : "transparent"
            }
            Design.Menu {
                id: chartMenu
                objectName: "analysisChartMenu-" + panel.chartId
                y: chartActions.height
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
                    onTriggered: pianoSettingsPopup.open()
                    visible: view.supportsKeyboard
                    height: visible ? implicitHeight : 0
                }
                Design.MenuSeparator { }
                Design.MenuItem {
                    text: qsTr("Remove chart")
                    enabled: panel.workspace.count > 1
                    onTriggered: panel.workspace.removeChart(panel.chartId)
                }
            }
            Popup {
                id: pianoSettingsPopup
                objectName: "analysisPianoSettingsPopup-" + panel.chartId
                x: 0
                y: chartActions.height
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
            }
        }
    }

    Connections {
        target: view
        function onSupportsKeyboardChanged() {
            if (!view.supportsKeyboard)
                pianoSettingsPopup.close();
        }
    }
}
