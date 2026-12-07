/**
 *  OpenForkMeasure
 *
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
import QtQuick.Dialogs
import QtQuick.Window
import OpenForkMeasure
import OpenForkMeasure.Analysis as Analysis
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Measurements as Measurements
import OpenForkMeasure.Design as Design

// Application-wide commands shared by the menu bar, the drawer menu and keyboard shortcuts.
// Living inside the main window keeps the shortcuts working when no menu bar is shown (iOS).
Item {
    id: root

    required property Window mainWindow
    required property bool measurementsMode
    required property Elements.PropertiesBar propertiesBar
    required property Analysis.ChartsSetup analysisCharts
    required property Measurements.MeasurementsView measurementsView
    required property FileDialog projectOpenDialog
    required property FileDialog projectSaveDialog
    required property FileDialog importFileDialog
    required property Shortcuts shortcutEditor
    required property About aboutPopup
    readonly property bool analysis: !root.measurementsMode
    readonly property bool measurements: root.measurementsMode
    readonly property bool fullScreenSupported: Qt.platform.os !== "ios" && Qt.platform.os !== "android"
    property alias newProject: newProjectAction
    property alias openProject: openProjectAction
    property alias saveProject: saveProjectAction
    property alias importData: importDataAction
    property alias settings: settingsAction
    property alias quit: quitAction
    property alias shortcuts: shortcutsAction
    property alias about: aboutAction
    property alias toggleMode: toggleModeAction
    property alias toggleAppearance: toggleAppearanceAction
    property alias fullScreen: fullScreenAction
    property alias resetLayout: resetLayoutAction
    property alias addInput: addInputAction
    property alias addMath: addMathAction
    property alias addStandardLine: addStandardLineAction
    property alias addFilter: addFilterAction
    property alias addEqualizer: addEqualizerAction
    property alias addWindowing: addWindowingAction
    property alias addGroup: addGroupAction
    property alias storeAll: storeAllAction
    property alias resetAverages: resetAveragesAction
    property alias toggleTarget: toggleTargetAction
    property alias layout1: layout1Action
    property alias layout2: layout2Action
    property alias layout3: layout3Action
    property alias equalHeights: equalHeightsAction
    property alias calculator: calculatorAction
    property alias recording: recordingAction
    property alias newMeasurementsWindow: newMeasurementsWindowAction
    property alias newAnalysisWindow: newAnalysisWindowAction

    signal modeToggleRequested
    signal measurementsWindowRequested(string jobId)
    signal analysisWindowRequested
    signal layoutResetRequested

    function sequence(id: string): string {
        return ShortcutRegistry.sequences.primary(id);
    }

    function newWorkspace() {
        root.propertiesBar.clear();
        Sources.reset();
    }

    objectName: "mainActions"

    Action {
        id: newProjectAction

        text: qsTr("&New")
        shortcut: root.sequence("file.new")

        onTriggered: newWorkspaceConfirmation.open()
    }

    Action {
        id: openProjectAction

        text: qsTr("&Open…")
        shortcut: root.sequence("file.open")

        onTriggered: root.projectOpenDialog.open()
    }

    Action {
        id: saveProjectAction

        text: qsTr("&Save…")
        shortcut: root.sequence("file.save")

        onTriggered: root.projectSaveDialog.open()
    }

    Action {
        id: importDataAction

        text: qsTr("&Import…")
        shortcut: root.sequence("file.import")

        onTriggered: root.importFileDialog.open()
    }

    Action {
        id: settingsAction

        text: qsTr("Se&ttings…")
        shortcut: root.sequence("app.settings")

        onTriggered: root.shortcutEditor.open()
    }

    Action {
        id: quitAction

        text: qsTr("&Quit")
        shortcut: StandardKey.Quit

        onTriggered: root.mainWindow.close()
    }

    Action {
        id: shortcutsAction

        text: qsTr("&Keyboard Shortcuts…")
        shortcut: root.sequence("help.shortcuts")

        onTriggered: root.shortcutEditor.open()
    }

    Action {
        id: aboutAction

        text: qsTr("A&bout")

        onTriggered: root.aboutPopup.open()
    }

    Action {
        id: toggleModeAction

        text: root.measurementsMode ? qsTr("&Analysis") : qsTr("&Measurements")
        shortcut: root.sequence("view.toggleMode")

        onTriggered: root.modeToggleRequested()
    }

    Action {
        id: toggleAppearanceAction

        text: ApplicationAppearance.darkMode ? qsTr("&Light Mode") : qsTr("&Dark Mode")
        shortcut: root.sequence("view.toggleAppearance")

        onTriggered: ApplicationAppearance.darkMode = !ApplicationAppearance.darkMode
    }

    Action {
        id: resetLayoutAction

        text: qsTr("&Reset Layout…")
        shortcut: root.sequence("view.resetLayout")
        enabled: root.analysis || root.measurementsView.layoutResettable

        onTriggered: root.layoutResetRequested()
    }

    Action {
        id: fullScreenAction

        text: root.mainWindow.visibility === Window.FullScreen ? qsTr("Exit &Full Screen") : qsTr("Enter &Full Screen")
        shortcut: root.sequence("view.fullScreen")
        enabled: root.fullScreenSupported

        onTriggered: {
            if (root.mainWindow.visibility === Window.FullScreen)
                root.mainWindow.showNormal();
            else
                root.mainWindow.showFullScreen();
        }
    }

    Action {
        id: addInputAction

        text: qsTr("Add &Input")
        shortcut: root.sequence("analysis.addInput")
        enabled: root.analysis

        onTriggered: Sources.addInput()
    }

    Action {
        id: addMathAction

        text: qsTr("Add Ma&th Source")
        shortcut: root.sequence("analysis.addMath")
        enabled: root.analysis

        onTriggered: Sources.addUnion()
    }

    Action {
        id: addStandardLineAction

        text: qsTr("Add Standard &Line")
        shortcut: root.sequence("analysis.addStandardLine")
        enabled: root.analysis

        onTriggered: Sources.addStandardLine()
    }

    Action {
        id: addFilterAction

        text: qsTr("Add &Filter")
        shortcut: root.sequence("analysis.addFilter")
        enabled: root.analysis

        onTriggered: Sources.addFilter()
    }

    Action {
        id: addEqualizerAction

        text: qsTr("Add &Equalizer")
        shortcut: root.sequence("analysis.addEqualizer")
        enabled: root.analysis

        onTriggered: Sources.addEqualizer()
    }

    Action {
        id: addWindowingAction

        text: qsTr("Add &Windowing")
        shortcut: root.sequence("analysis.addWindowing")
        enabled: root.analysis

        onTriggered: Sources.addWindowing()
    }

    Action {
        id: addGroupAction

        text: qsTr("Add &Group")
        shortcut: root.sequence("analysis.addGroup")
        enabled: root.analysis

        onTriggered: Sources.addGroup()
    }

    Action {
        id: storeAllAction

        text: qsTr("&Store All Active Inputs")
        shortcut: root.sequence("analysis.storeAll")
        enabled: root.analysis

        onTriggered: {
            for (let i = 0; i < Sources.count; i++) {
                const source = Sources.get(i).data;
                if (source && source.active) {
                    const stored = source.store();
                    if (stored && stored.data) {
                        const storedData = stored.data as Stored;
                        storedData.autoName(source.name);
                        storedData.active = true;
                        Sources.appendItem(stored, true);
                    }
                }
            }
        }
    }

    Action {
        id: resetAveragesAction

        text: qsTr("&Reset Averages")
        shortcut: root.sequence("analysis.resetAverages")
        enabled: root.analysis

        onTriggered: {
            for (let i = 0; i < Sources.count; i++) {
                const source = Sources.get(i).data as InputSource;
                if (source && source.objectName === "Input")
                    source.resetAverage();
            }
        }
    }

    Action {
        id: toggleTargetAction

        text: TargetTraceModel.show ? qsTr("Hide &Target") : qsTr("Show &Target")
        shortcut: root.sequence("analysis.toggleTarget")
        enabled: root.analysis

        onTriggered: TargetTraceModel.show = !TargetTraceModel.show
    }

    Action {
        id: layout1Action

        text: qsTr("&One Chart")
        shortcut: root.sequence("analysis.layout1")
        enabled: root.analysis

        onTriggered: root.analysisCharts.quickLayout(1)
    }

    Action {
        id: layout2Action

        text: qsTr("T&wo Charts")
        shortcut: root.sequence("analysis.layout2")
        enabled: root.analysis

        onTriggered: root.analysisCharts.quickLayout(2)
    }

    Action {
        id: layout3Action

        text: qsTr("Th&ree Charts")
        shortcut: root.sequence("analysis.layout3")
        enabled: root.analysis

        onTriggered: root.analysisCharts.quickLayout(3)
    }

    Action {
        id: equalHeightsAction

        text: qsTr("&Equal Chart Heights")
        shortcut: root.sequence("analysis.equalHeights")
        enabled: root.analysis

        onTriggered: root.analysisCharts.autoHeight()
    }

    Action {
        id: calculatorAction

        text: qsTr("Wavelength &Calculator")
        shortcut: root.sequence("analysis.calculator")
        enabled: root.analysis

        onTriggered: root.propertiesBar.open(null, calculatorProperties)
    }

    Action {
        id: recordingAction

        text: root.measurementsView.recordingActionText
        shortcut: root.sequence("measurements.recording")
        enabled: root.measurements && root.measurementsView.recordingActionAvailable

        onTriggered: root.measurementsView.triggerRecordingAction()
    }

    Action {
        id: newAnalysisWindowAction

        text: qsTr("New Analysis &Window")
        shortcut: root.sequence("analysis.newWindow")
        enabled: root.analysis

        onTriggered: root.analysisWindowRequested()
    }

    Action {
        id: newMeasurementsWindowAction

        text: qsTr("New &Measurements Window")
        shortcut: root.sequence("measurements.newWindow")
        enabled: root.measurements

        onTriggered: root.measurementsWindowRequested(root.measurementsView.selectedJobId)
    }

    Component {
        id: calculatorProperties

        Analysis.Calculator {
        }
    }

    Design.ConfirmationDialog {
        id: newWorkspaceConfirmation

        objectName: "newWorkspaceConfirmation"
        title: qsTr("Create new workspace?")
        message: qsTr("The current workspace is closed. Unfinished preparations are discarded; recorded measurements stay in the workspace.")
        confirmText: qsTr("Create")
        destructive: true

        onAccepted: root.newWorkspace()
    }
}
