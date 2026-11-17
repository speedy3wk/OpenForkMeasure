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
import QtQuick.Layouts
import QtQml
import QtQuick.Controls.Material
import QtQuick.Templates as Templates

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Remote as RemoteUI
import OpenForkMeasure.Source
import OpenForkMeasure.Design as Design

/**
 * SideBar
 *
 * There are all current active measurements, stores and sound sources
 * at the sidebar item.
 *
 * For detail settings the bottom bar is used.
 */
Item {
    id: sidebar
    required property PropertiesBar propertiesBar
    required property Charts analysisCharts
    required property Templates.Drawer navigationMenu
    required property Templates.Popup aboutPopup
    required property Templates.Dialog confirmDialog
    required property bool analysisActive
    readonly property int springLoadInterval: 1500

    component SourcePage: ColumnLayout {
        final property var group: null
        final property SourceList sources
    }

    Rectangle {
        anchors.fill: parent
        color: Design.Theme.surface
    }

    Dialog {
        id: presetNameDialog
        objectName: "analysisPresetNameDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent.width - 32)
        property string mode: "new"
        modal: true
        title: mode === "new" ? qsTr("Save Analysis View") : qsTr("Rename Analysis View")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: presetName.forceActiveFocus()
        onAccepted: {
            if (mode === "new")
                sidebar.analysisCharts.savePreset(presetName.text);
            else
                sidebar.analysisCharts.renamePreset(
                    sidebar.analysisCharts.currentPresetId, presetName.text);
        }
        contentItem: ColumnLayout {
            Design.Label {
                text: qsTr("Only the analysis layout, chart settings and trace selections are saved.")
                wrapMode: Text.WordWrap
                Layout.preferredWidth: 340
            }
            Design.TextField {
                id: presetName
                objectName: "analysisPresetName"
                Layout.fillWidth: true
                placeholderText: qsTr("View name")
                onAccepted: presetNameDialog.accept()
            }
        }
    }

    Dialog {
        id: deletePresetDialog
        objectName: "deleteAnalysisPresetDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent.width - 32)
        modal: true
        title: qsTr("Delete analysis view?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: sidebar.analysisCharts.deletePreset(
                        sidebar.analysisCharts.currentPresetId)
        contentItem: ColumnLayout {
            Design.Label {
                Layout.preferredWidth: 340
                text: qsTr("Delete “%1”? The current view and sources remain unchanged.").arg(presetSelector.currentText)
                wrapMode: Text.WordWrap
            }
        }
    }

    // Default width keeps the generator controls on one row.
    readonly property int defaultWidth: Math.ceil(generator.singleRowWidth + 2 * sidebarContent.anchors.margins)

    ColumnLayout {
        id: sidebarContent
        anchors.fill: parent
        anchors.margins: 8
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Design.ComboBox {
                id: presetSelector
                objectName: "analysisPresetSelector"
                Layout.fillWidth: true
                Layout.minimumWidth: 100
                textRole: "name"
                Accessible.name: qsTr("Analysis view preset")
                model: {
                    const entries = [{id: "", name: qsTr("Current view")}];
                    for (const preset of sidebar.analysisCharts.presets)
                        entries.push(preset);
                    return entries;
                }
                currentIndex: selectedIndex()
                function selectedIndex(): int {
                    return Math.max(0, model.findIndex(function(entry: var): bool {
                        return entry.id === sidebar.analysisCharts.currentPresetId;
                    }));
                }
                onActivated: function(index: int): void {
                    const id = model[index].id;
                    if (id)
                        sidebar.analysisCharts.applyPreset(id);
                    else
                        sidebar.analysisCharts.clearPresetSelection();
                    currentIndex = Qt.binding(selectedIndex);
                }
            }
            Design.ToolButton {
                id: presetActions
                objectName: "analysisPresetActions"
                text: "⋯"
                font.pixelSize: Design.Theme.fontSizeTitle
                Accessible.name: qsTr("Analysis preset actions")
                onClicked: presetMenu.open()
                Design.Menu {
                    id: presetMenu
                    y: presetActions.height
                        Design.MenuItem {
                        objectName: "newAnalysisPreset"
                        text: qsTr("Save View As…")
                        onTriggered: {
                            presetNameDialog.mode = "new";
                            presetName.text = "";
                            presetNameDialog.open();
                        }
                    }
                    Design.MenuItem {
                        objectName: "updateAnalysisPreset"
                        text: qsTr("Update Selected View")
                        enabled: !!sidebar.analysisCharts.currentPresetId
                        onTriggered: sidebar.analysisCharts.updatePreset(sidebar.analysisCharts.currentPresetId)
                    }
                    Design.MenuItem {
                        objectName: "renameAnalysisPreset"
                        text: qsTr("Rename…")
                        enabled: !!sidebar.analysisCharts.currentPresetId
                        onTriggered: {
                            presetNameDialog.mode = "rename";
                            presetName.text = presetSelector.currentText;
                            presetNameDialog.open();
                        }
                    }
                    Design.MenuSeparator {}
                    Design.MenuItem {
                        objectName: "deleteAnalysisPreset"
                        text: qsTr("Delete View…")
                        enabled: !!sidebar.analysisCharts.currentPresetId
                        onTriggered: deletePresetDialog.open()
                    }
                }
            }
            Design.Button {
                font.family: Design.Theme.iconFontFamily
                font.pixelSize: Design.Theme.fontSizeGlyphLarge
                text: "\uf0C9"
                flat: true
                onClicked: sidebar.navigationMenu.open();
                visible: ApplicationAppearance.showMenuBar ? false : true
            }
        }

        Design.Divider {}

        Generator {
            id: generator
            objectName: "analysisGenerator"
            propertiesBar: sidebar.propertiesBar
            analysisActive: sidebar.analysisActive
        }

        Design.Divider {}

        TargetTrace {
            propertiesBar: sidebar.propertiesBar
            visible: TargetTraceModel.show
        }

        StackView {
            id: sideList
            objectName: "analysisSourceStack"
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignHCenter
            Layout.margins: 0

            initialItem: sourceLayoutComponent

            function openGroup(group: var): void {
                sideList.push(sourceLayoutComponent, { group: group });
            }
        }
        Component {
            id: sourceLayoutComponent

            SourcePage {
                id: sourcePage
                sources: sourcesLayout.sources
                spacing: 0

                property QtObject dialogs: QtObject {
                    property Dialog averageDialog: Dialog {
                        id: averageTracesDialog
                        objectName: "averageAnalysisTracesDialog"
                        parent: Overlay.overlay
                        anchors.centerIn: parent
                        width: Math.min(440, parent.width - 32)
                        modal: true
                        title: qsTr("Average selected traces")
                        standardButtons: Dialog.Ok | Dialog.Cancel
                        onAccepted: {
                            if (!sourcePage.sources.averageAnalysisTraces(sourcesLayout.selectedTraceIds, averageMethod.currentIndex))
                                Notifier.showError(sourcePage.sources.traceError);
                        }
                        contentItem: ColumnLayout {
                            Design.Label {
                                Layout.fillWidth: true
                                text: qsTr("The sources remain unchanged. The new live average is added to this group.")
                                wrapMode: Text.WordWrap
                            }
                            Design.ComboBox {
                                id: averageMethod
                                objectName: "analysisAverageMethod"
                                Layout.fillWidth: true
                                model: [qsTr("Vector (coherent)"),
                                        qsTr("Linear magnitude and circular phase"),
                                        qsTr("dB (geometric magnitude)"),
                                        qsTr("Power (RMS magnitude)")]
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                text: averageMethod.currentIndex === 0
                                      ? qsTr("Vector averaging requires matching frequency and impulse time axes.")
                                      : qsTr("These methods average phase circularly; the impulse response is not available. Frequency axes and sample rates must match.")
                                wrapMode: Text.WordWrap
                                color: Design.Theme.secondary
                            }
                        }
                    }

                    property Dialog deleteDialog: Dialog {
                        id: deleteTracesDialog
                        objectName: "deleteAnalysisTracesDialog"
                        parent: Overlay.overlay
                        anchors.centerIn: parent
                        width: Math.min(420, parent.width - 32)
                        modal: true
                        title: qsTr("Delete selected traces?")
                        standardButtons: Dialog.Ok | Dialog.Cancel
                        onAccepted: {
                            const current = sidebar.propertiesBar.currentObject;
                            const currentId = current && current.uuid ? String(current.uuid) : "";
                            const resetProperties = sourcesLayout.selectedTraceIds.indexOf(currentId) >= 0;
                            if (!sourcePage.sources.removeAnalysisTraces(sourcesLayout.selectedTraceIds)) {
                                Notifier.showError(sourcePage.sources.traceError);
                            } else {
                                if (resetProperties)
                                    sidebar.propertiesBar.reset();
                                sourcesLayout.selectedTraceIds = [];
                            }
                        }
                        contentItem: ColumnLayout {
                            Design.Label {
                                Layout.preferredWidth: 340
                                text: qsTr("This deletes the selected analysis sources. Protected traces and live measurements cannot be deleted in a bulk action.")
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }

                Rectangle {
                    objectName: "analysisGroupHeader"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 50
                    visible: sideList.depth > 1
                    color: "transparent"
                    border.color: sourcePage.group && sourcePage.group.data ? sourcePage.group.data.color : "transparent"

                    RowLayout {
                        height: 50
                        width: parent.width

                        Design.Label {
                            Layout.preferredWidth: 28+16
                            font.family: Design.Theme.iconFontFamily
                            text: "\ue80A"
                            horizontalAlignment: Qt.AlignHCenter
                        }

                        Design.Label {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignVCenter
                            text: sourcePage.group && sourcePage.group.data ? sourcePage.group.data.name : ""
                            font.weight: Font.DemiBold
                        }

                    }
                    TapHandler {
                        objectName: "analysisGroupNavigation"
                        onDoubleTapped: sideList.pop();
                        onTapped: {
                            if (sourcePage.group && sourcePage.group.data) {
                                switch (sourcePage.group.data.objectName) {
                                    case "Group":
                                        sidebar.propertiesBar.open(sourcePage.group, groupProperties);
                                        break;
                                    case "Equalizer":
                                        sidebar.propertiesBar.open(sourcePage.group, equalizerProperties);
                                    break;
                                }
                            }
                        }
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.bottom: parent.bottom
                        height: 3
                        width: headerSpring.running ? parent.width : 0
                        visible: headerDrop.containsDrag
                        color: Design.Theme.accent
                        Behavior on width {
                            enabled: headerSpring.running
                            NumberAnimation { duration: headerSpring.interval }
                        }
                    }

                    Timer {
                        id: headerSpring
                        interval: sidebar.springLoadInterval
                        onTriggered: {
                            if (headerDrop.containsDrag && sourcePage.StackView.status === StackView.Active)
                                sideList.pop();
                        }
                    }

                    DropArea {
                        id: headerDrop
                        objectName: "analysisGroupHeaderDrop"
                        anchors { fill: parent; margins: 0 }
                        onEntered: function(event) {
                            if (!(event.source as TraceDragProxy)) {
                                event.accepted = false;
                                return;
                            }
                            headerSpring.restart();
                        }
                        onExited: headerSpring.stop()
                        onDropped: function(event) {
                            headerSpring.stop();
                            const parentPage = sideList.get(sourcePage.StackView.index - 1, StackView.DontLoad) as SourcePage;
                            const drag = event.source as TraceDragProxy;
                            const origin = drag ? drag.origin : null;
                            const destination = parentPage ? parentPage.sources : null;
                            if (!sourcePage.group || !origin || !destination) {
                                event.accepted = false;
                                return;
                            }
                            if (origin !== destination && !origin.moveItemTo(drag.source.uuid, destination))
                                Notifier.showError(origin.traceError);
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Design.Label {
                        Layout.fillWidth: true
                        text: sourcesLayout.selectionMode
                              ? qsTr("%1 selected").arg(sourcesLayout.selectedTraceIds.length)
                              : qsTr("Traces")
                        elide: Text.ElideRight
                        color: Design.Theme.secondary
                    }
                    Design.ToolButton {
                        objectName: "analysisTraceSelectionToggle"
                        text: sourcesLayout.selectionMode ? qsTr("Done") : qsTr("Select")
                        Accessible.name: qsTr("Select multiple traces")
                        onClicked: {
                            sourcesLayout.selectionMode = !sourcesLayout.selectionMode;
                            if (!sourcesLayout.selectionMode)
                                sourcesLayout.selectedTraceIds = [];
                        }
                    }
                    Design.ToolButton {
                        id: traceActions
                        objectName: "analysisTraceActions"
                        text: "⋯"
                        font.pixelSize: Design.Theme.fontSizeTitle
                        Accessible.name: qsTr("Trace actions")
                        onClicked: traceMenu.open()
                        Design.Menu {
                            id: traceMenu
                            objectName: "analysisTraceMenu"
                            y: traceActions.height
                                        Design.MenuItem {
                                objectName: "selectAllAnalysisTraces"
                                text: qsTr("Select all")
                                enabled: sourcePage.sources && sourcePage.sources.count > 0
                                onTriggered: {
                                    sourcesLayout.selectionMode = true;
                                    sourcesLayout.selectAllTraces(false);
                                }
                            }
                            Design.MenuItem {
                                text: qsTr("Select favorites")
                                enabled: sourcePage.sources && sourcePage.sources.count > 0
                                onTriggered: {
                                    sourcesLayout.selectionMode = true;
                                    sourcesLayout.selectAllTraces(true);
                                }
                            }
                            Design.MenuItem {
                                text: qsTr("Clear selection")
                                enabled: sourcesLayout.selectedTraceIds.length > 0
                                onTriggered: sourcesLayout.selectedTraceIds = []
                            }
                            Design.MenuSeparator {}
                            Design.MenuItem {
                                objectName: "protectAnalysisTraces"
                                text: qsTr("Protect selected")
                                enabled: sourcesLayout.selectedTraceIds.length > 0
                                onTriggered: {
                                    if (!sourcePage.sources.setTraceProtected(sourcesLayout.selectedTraceIds, true))
                                        Notifier.showError(sourcePage.sources.traceError);
                                }
                            }
                            Design.MenuItem {
                                text: qsTr("Remove protection")
                                enabled: sourcesLayout.selectedTraceIds.length > 0
                                onTriggered: {
                                    if (!sourcePage.sources.setTraceProtected(sourcesLayout.selectedTraceIds, false))
                                        Notifier.showError(sourcePage.sources.traceError);
                                }
                            }
                            Design.MenuItem {
                                objectName: "favoriteAnalysisTraces"
                                text: qsTr("Add to favorites")
                                enabled: sourcesLayout.selectedTraceIds.length > 0
                                onTriggered: {
                                    if (!sourcePage.sources.setTraceFavorite(sourcesLayout.selectedTraceIds, true))
                                        Notifier.showError(sourcePage.sources.traceError);
                                }
                            }
                            Design.MenuItem {
                                text: qsTr("Remove from favorites")
                                enabled: sourcesLayout.selectedTraceIds.length > 0
                                onTriggered: {
                                    if (!sourcePage.sources.setTraceFavorite(sourcesLayout.selectedTraceIds, false))
                                        Notifier.showError(sourcePage.sources.traceError);
                                }
                            }
                            Design.MenuSeparator {}
                            Design.MenuItem {
                                objectName: "newAnalysisGroup"
                                text: sourcesLayout.selectionMode ? qsTr("Create group from selection")
                                                                  : qsTr("New group")
                                enabled: !!sourcePage.sources && sourcePage.sources.acceptsTraces &&
                                         (!sourcesLayout.selectionMode || sourcesLayout.selectedTraceIds.length > 0)
                                onTriggered: {
                                    if (sourcesLayout.selectionMode
                                            ? sourcePage.sources.groupAnalysisTraces(sourcesLayout.selectedTraceIds)
                                            : sourcePage.sources.groupAnalysisTraces([]))
                                        sourcesLayout.selectedTraceIds = [];
                                    else
                                        Notifier.showError(sourcePage.sources.traceError);
                                }
                            }
                            Design.MenuSeparator {}
                            Design.MenuItem {
                                objectName: "averageAnalysisTraces"
                                text: qsTr("Average selected…")
                                enabled: sourcesLayout.selectedTraceIds.length >= 2
                                onTriggered: averageTracesDialog.open()
                            }
                            Design.MenuItem {
                                objectName: "storeAnalysisTraces"
                                text: qsTr("Store selected")
                                enabled: sourcesLayout.selectedTraceIds.length > 0
                                onTriggered: {
                                    if (!sourcePage.sources.storeAnalysisTraces(sourcesLayout.selectedTraceIds))
                                        Notifier.showError(sourcePage.sources.traceError);
                                }
                            }
                            Design.MenuItem {
                                objectName: "deleteAnalysisTraces"
                                text: qsTr("Delete selected…")
                                enabled: sourcesLayout.selectedTraceIds.length > 0
                                onTriggered: deleteTracesDialog.open()
                            }
                        }
                    }
                }

                SourceLayout {
                    id: sourcesLayout
                    propertiesBar: sidebar.propertiesBar
                    confirmDialog: sidebar.confirmDialog
                    dragProxy: traceDragProxy
                    springLoadInterval: sidebar.springLoadInterval
                    analysisActive: sidebar.analysisActive
                    onGroupOpenRequested: function(group) { sideList.openGroup(group); }
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    sources: sourcePage.group ? sourcePage.group.data.sourceList : Sources
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: 8

            MouseArea {
                Layout.alignment: Qt.AlignCenter
                Layout.preferredHeight: aboutButton.height + aboutButton.topPadding + aboutButton.bottomPadding
                Layout.fillWidth: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    sidebar.aboutPopup.open();
                }

                RowLayout {
                    spacing: 0
                    anchors.fill: parent
                    Layout.alignment: Qt.AlignCenter
                    Item {
                        Layout.fillWidth: true
                    }

                    Image {
                        source: "qrc:/images/icons/openforkmeasure-80.png"
                        Layout.preferredHeight: 30
                        Layout.preferredWidth: 30
                        Layout.alignment: Qt.AlignCenter

                        RotationAnimation on rotation {
                            id: rotateImage
                            from: 0
                            to: 360
                            duration: Design.Theme.durationSlow
                        }

                        Timer {
                            interval: 614657
                            running: true
                            repeat: true
                            onTriggered: rotateImage.start()
                        }
                    }

                    Design.Label {
                        id:aboutButton
                        text: "ABOUT"
                        verticalAlignment: Text.AlignVCenter
                        rightPadding: 8
                        leftPadding: 8
                        bottomPadding: 8
                        topPadding: 8
                        font.pointSize: 11
                        Material.foreground: Material.Indigo
                        Layout.preferredHeight: 48
                    }

                    Item {
                        Layout.fillWidth: true
                    }
                }
            }

            Design.Button {
                font.family: Design.Theme.iconFontFamily
                text: "\ue807"
                flat: true

                PropertiesOpener {
                   propertiesBar: sidebar.propertiesBar
                   propertiesComponent: RemoteUI.RemoteProperties {}
                   onClicked: {
                       open();
                   }
                }
            }

            Item {
                Layout.preferredWidth: 0.1
            }
        }
    }

    Component { id: groupProperties; GroupProperties {} }
    Component { id: equalizerProperties; EqualizerProperties {} }

    TraceDragProxy {
        id: traceDragProxy
        anchors.fill: parent
        z: 100
    }
}
