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
import QtQuick
import QtQuick.Controls
import OpenForkMeasure

// Application-wide commands shared by the menu bar, the drawer menu and keyboard shortcuts.
// Living inside the main window keeps the shortcuts working when no menu bar is shown (iOS).
Item {
    id: root

    readonly property bool analysis: !applicationWindow.measurementMode
    readonly property bool measurements: applicationWindow.measurementMode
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
    property alias addMeasurement: addMeasurementAction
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
    property alias newWindow: newWindowAction

    function sequence(id) {
        return (ShortcutRegistry.sequences[id] || [])[0] || "";
    }

    function closeAccepted() {
        applicationWindow.properiesbar.clear();
        sourceList.reset();
        closeRejected();
    }
    function closeRejected() {
        applicationWindow.dialog.accepted.disconnect(closeAccepted);
        applicationWindow.dialog.rejected.disconnect(closeRejected);
    }

    Action {
        id: newProjectAction
        text: qsTr("&New")
        shortcut: root.sequence("file.new")
        onTriggered: {
            applicationWindow.dialog.title = qsTr("Create new workspace?");
            applicationWindow.dialog.accepted.connect(root.closeAccepted);
            applicationWindow.dialog.rejected.connect(root.closeRejected);
            applicationWindow.dialog.open();
        }
    }
    Action {
        id: openProjectAction
        text: qsTr("&Open…")
        shortcut: root.sequence("file.open")
        onTriggered: openDialog.open()
    }
    Action {
        id: saveProjectAction
        text: qsTr("&Save…")
        shortcut: root.sequence("file.save")
        onTriggered: saveDialog.open()
    }
    Action {
        id: importDataAction
        text: qsTr("&Import…")
        shortcut: root.sequence("file.import")
        onTriggered: importDialog.open()
    }
    Action {
        id: settingsAction
        text: qsTr("Se&ttings…")
        shortcut: root.sequence("app.settings")
        onTriggered: shortcutsPopup.open()
    }
    Action {
        id: quitAction
        text: qsTr("&Quit")
        shortcut: StandardKey.Quit
        onTriggered: applicationWindow.close()
    }
    Action {
        id: shortcutsAction
        text: qsTr("&Keyboard Shortcuts…")
        shortcut: root.sequence("help.shortcuts")
        onTriggered: shortcutsPopup.open()
    }
    Action {
        id: aboutAction
        text: qsTr("A&bout")
        onTriggered: aboutpopup.open()
    }

    Action {
        id: toggleModeAction
        text: applicationWindow.measurementMode ? qsTr("&Analysis") : qsTr("&Measurements")
        shortcut: root.sequence("view.toggleMode")
        onTriggered: applicationWindow.measurementMode = !applicationWindow.measurementMode
    }
    Action {
        id: toggleAppearanceAction
        text: applicationAppearance.darkMode ? qsTr("&Light Mode") : qsTr("&Dark Mode")
        shortcut: root.sequence("view.toggleAppearance")
        onTriggered: applicationAppearance.darkMode = !applicationAppearance.darkMode
    }
    Action {
        id: fullScreenAction
        text: applicationWindow.visibility === Window.FullScreen ? qsTr("Exit &Full Screen") : qsTr("Enter &Full Screen")
        shortcut: root.sequence("view.fullScreen")
        enabled: root.fullScreenSupported
        onTriggered: {
            if (applicationWindow.visibility === Window.FullScreen)
                applicationWindow.showNormal();
            else
                applicationWindow.showFullScreen();
        }
    }

    Action {
        id: addMeasurementAction
        text: qsTr("Add &Measurement")
        shortcut: root.sequence("analysis.addMeasurement")
        enabled: root.analysis
        onTriggered: sourceList.addMeasurement()
    }
    Action {
        id: addMathAction
        text: qsTr("Add Ma&th Source")
        shortcut: root.sequence("analysis.addMath")
        enabled: root.analysis
        onTriggered: sourceList.addUnion()
    }
    Action {
        id: addStandardLineAction
        text: qsTr("Add Standard &Line")
        shortcut: root.sequence("analysis.addStandardLine")
        enabled: root.analysis
        onTriggered: sourceList.addStandardLine()
    }
    Action {
        id: addFilterAction
        text: qsTr("Add &Filter")
        shortcut: root.sequence("analysis.addFilter")
        enabled: root.analysis
        onTriggered: sourceList.addFilter()
    }
    Action {
        id: addEqualizerAction
        text: qsTr("Add &Equalizer")
        shortcut: root.sequence("analysis.addEqualizer")
        enabled: root.analysis
        onTriggered: sourceList.addEqualizer()
    }
    Action {
        id: addWindowingAction
        text: qsTr("Add &Windowing")
        shortcut: root.sequence("analysis.addWindowing")
        enabled: root.analysis
        onTriggered: sourceList.addWindowing()
    }
    Action {
        id: addGroupAction
        text: qsTr("Add &Group")
        shortcut: root.sequence("analysis.addGroup")
        enabled: root.analysis
        onTriggered: sourceList.addGroup()
    }
    Action {
        id: storeAllAction
        text: qsTr("&Store All Active Measurements")
        shortcut: root.sequence("analysis.storeAll")
        enabled: root.analysis
        onTriggered: {
            for (let i = 0; i < sourceList.count; i++) {
                const source = sourceList.get(i).data;
                if (source && source.active) {
                    const stored = source.store();
                    if (stored && stored.data) {
                        stored.data.autoName(source.name);
                        stored.data.active = true;
                        sourceList.appendItem(stored, true);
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
            for (let i = 0; i < sourceList.count; i++) {
                const source = sourceList.get(i).data;
                if (source && source.objectName === "Measurement")
                    source.resetAverage();
            }
        }
    }
    Action {
        id: toggleTargetAction
        text: targetTraceModel.show ? qsTr("Hide &Target") : qsTr("Show &Target")
        shortcut: root.sequence("analysis.toggleTarget")
        enabled: root.analysis
        onTriggered: targetTraceModel.show = !targetTraceModel.show
    }
    Action {
        id: layout1Action
        text: qsTr("&One Chart")
        shortcut: root.sequence("analysis.layout1")
        enabled: root.analysis
        onTriggered: applicationWindow.charts.quickLayout(1)
    }
    Action {
        id: layout2Action
        text: qsTr("T&wo Charts")
        shortcut: root.sequence("analysis.layout2")
        enabled: root.analysis
        onTriggered: applicationWindow.charts.quickLayout(2)
    }
    Action {
        id: layout3Action
        text: qsTr("Th&ree Charts")
        shortcut: root.sequence("analysis.layout3")
        enabled: root.analysis
        onTriggered: applicationWindow.charts.quickLayout(3)
    }
    Action {
        id: equalHeightsAction
        text: qsTr("&Equal Chart Heights")
        shortcut: root.sequence("analysis.equalHeights")
        enabled: root.analysis
        onTriggered: applicationWindow.charts.autoHeight()
    }
    Action {
        id: calculatorAction
        text: qsTr("Wavelength &Calculator")
        shortcut: root.sequence("analysis.calculator")
        enabled: root.analysis
        onTriggered: applicationWindow.properiesbar.open(null, calculatorProperties)
    }

    Action {
        id: recordingAction
        text: measurementPane.recordingActionText
        shortcut: root.sequence("measurements.recording")
        enabled: root.measurements && measurementPane.recordingActionAvailable
        onTriggered: measurementPane.triggerRecordingAction()
    }
    Action {
        id: newWindowAction
        text: qsTr("New Measurement &Window")
        shortcut: root.sequence("measurements.newWindow")
        enabled: root.measurements
        onTriggered: applicationWindow.openMeasurementWindow(measurementPane.selectedJobId, "")
    }

    Component { id: calculatorProperties; Calculator {} }
}
