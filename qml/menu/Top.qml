/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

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
import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQml.Models 2.12
import QtQuick.Controls.Material 2.1
import OpenForkMeasureModule 1.0
import "." as Compat

MenuBar {
    id: menuBar;

    Menu {
        title: qsTr("&File")
        Compat.MenuItem {
            text: qsTr("&New")
            shortcut: StandardKey.New
            onTriggered: {
                dialog.title = qsTr("Create new workspace?")
                dialog.accepted.connect(closeAccepted);
                dialog.rejected.connect(closeRejected);
                dialog.open();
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
        }
        Compat.MenuItem {
            text: qsTr("&Save")
            shortcut: StandardKey.Save
            onTriggered: saveDialog.open();
        }
        Compat.MenuItem {
            text: qsTr("&Open")
            shortcut: StandardKey.Open
            onTriggered: openDialog.open()
        }

        Menu {
            title: qsTr("Recent projects")
            id: recentFilesMenu

            RecentFilesModel {
                id: recentFilesModel
                settings: applicationSettings.getGroup("recentFiles");
                onProjectFolderChanged: {
                    let folder = recentFilesModel.projectFolder();
                    if (folder) {
                        openDialog.currentFolder = folder;
                        saveDialog.currentFolder = folder;
                    }
                }
            }

            Connections {
                target: sourceList
                function onLoaded(url) {
                    recentFilesModel.addUrl(url);
                }
            }

            Connections {
                target: saveDialog
                function onAccepted() {
                    recentFilesModel.storeProjectFolder(saveDialog.selectedFile);
                }
            }

            Connections {
                target: openDialog
                function onAccepted() {
                    recentFilesModel.storeProjectFolder(openDialog.selectedFile);
                }
            }

            Instantiator {
                model: recentFilesModel
                Compat.MenuItem {
                    text: model.fileName
                    onTriggered: sourceList.load(model.url)
                }
                onObjectAdded: function(index, object) { recentFilesMenu.insertItem(index, object); }
                onObjectRemoved: function(index, object) { recentFilesMenu.removeItem(object); }
            }

            MenuSeparator {
                visible: recentFilesModel.count > 0
            }

            Compat.MenuItem {
                text: "Clear menu"
                enabled: recentFilesModel.count > 0
                onTriggered: recentFilesModel.clear()
            }
        }
        Compat.MenuItem {
            text: qsTr("&Import")
            shortcut: "Ctrl+I"
            onTriggered: importDialog.open()
        }
        Compat.MenuItem {
            text: qsTr("&Add measurement")
            shortcut: "Ctrl+A"
            onTriggered: sourceList.addMeasurement();
        }
        Compat.MenuItem {
            text: qsTr("&Add math source")
            shortcut: "Ctrl+M"
            onTriggered: sourceList.addUnion();
        }
        Compat.MenuItem {
            text: qsTr("&Add standard line")
            shortcut: "Ctrl+L"
            onTriggered: sourceList.addStandardLine();
        }
        Compat.MenuItem {
            text: qsTr("&Add filter")
            shortcut: "Ctrl+F"
            onTriggered: sourceList.addFilter();
        }
        Compat.MenuItem {
            text: qsTr("&Add equalizer")
            shortcut: "Ctrl+E"
            onTriggered: sourceList.addEqualizer();
        }
        Compat.MenuItem {
            text: qsTr("&Add windowing")
            shortcut: "Ctrl+W"
            onTriggered: sourceList.addWindowing();
        }
        Compat.MenuItem {
            text: qsTr("&Add Group")
            shortcut: "Ctrl+0"
            onTriggered: sourceList.addGroup();
        }
        Compat.MenuItem {
            text: qsTr("&Show target")
            shortcut: "Ctrl+T"
            checkable: true
            checked: targetTraceModel.show
            onCheckedChanged: targetTraceModel.show = checked
        }
        Compat.MenuItem {
            text: qsTr("Quit")
            shortcut: StandardKey.Quit
            onTriggered: applicationWindow.close();
        }
    }
    Menu {
        title: qsTr("&View")
        Compat.MenuItem {
            text: qsTr("Sound level && protocol")
            onTriggered: applicationWindow.openSoundLevelWorkspace()
        }
        Compat.MenuItem {
            id: darkModeSelect
            text: qsTr("&Dark Mode")
            shortcut: "Ctrl+D"
            checkable: true
            checked: applicationAppearance.darkMode
            onCheckedChanged: {
                applicationAppearance.darkMode = darkModeSelect.checked;
            }
        }
        Compat.MenuItem {
            id: calculator
            text: qsTr("&Calculator")
            shortcut: "Ctrl+K"
            checkable: false
            onTriggered: {
                applicationWindow.properiesbar.open(null, "qrc:/Calculator.qml");
            }
        }
        Compat.MenuItem {
            id: experimentFunctions
            text: qsTr("&Experiment functions")
            checkable: true
            checked: applicationAppearance.experimentFunctions
            onCheckedChanged: {
                applicationAppearance.experimentFunctions = experimentFunctions.checked;
            }
        }
    }

    Menu {
        title: qsTr("&Help")
        Compat.MenuItem {
            text: qsTr("&Shortcuts")
            shortcut: "F1"
            checkable: false
            onTriggered: shortcutsPopup.open();
        }
        Compat.MenuItem {
            text: qsTr("About")
            onTriggered: aboutpopup.open();
            shortcut: "F2"
        }
        Compat.MenuItem {
            text: qsTr("Check for update")
            shortcut: "F3"
            enabled: false
            // onTriggered: update.show();
        }
    }
}
