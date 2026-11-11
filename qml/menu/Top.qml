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
        Compat.MenuItem { action: appActions.newProject }
        Compat.MenuItem { action: appActions.openProject }

        Menu {
            title: qsTr("Recent Projects")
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
                text: qsTr("Clear Menu")
                enabled: recentFilesModel.count > 0
                onTriggered: recentFilesModel.clear()
            }
        }
        Compat.MenuItem { action: appActions.saveProject }
        Compat.MenuItem { action: appActions.importData }
        MenuSeparator {}
        Compat.MenuItem { action: appActions.settings }
        Compat.MenuItem { action: appActions.quit }
    }
    Menu {
        title: qsTr("&Analysis")
        Compat.MenuItem { action: appActions.addMeasurement }
        Compat.MenuItem { action: appActions.addMath }
        Compat.MenuItem { action: appActions.addStandardLine }
        Compat.MenuItem { action: appActions.addFilter }
        Compat.MenuItem { action: appActions.addEqualizer }
        Compat.MenuItem { action: appActions.addWindowing }
        Compat.MenuItem { action: appActions.addGroup }
        MenuSeparator {}
        Compat.MenuItem { action: appActions.storeAll }
        Compat.MenuItem { action: appActions.resetAverages }
        MenuSeparator {}
        Compat.MenuItem { action: appActions.toggleTarget }
        Compat.MenuItem { action: appActions.layout1 }
        Compat.MenuItem { action: appActions.layout2 }
        Compat.MenuItem { action: appActions.layout3 }
        Compat.MenuItem { action: appActions.equalHeights }
        MenuSeparator {}
        Compat.MenuItem { action: appActions.calculator }
    }
    Menu {
        title: qsTr("&Measurements")
        Compat.MenuItem { action: appActions.recording }
        Compat.MenuItem { action: appActions.newWindow }
    }
    Menu {
        title: qsTr("&View")
        Compat.MenuItem {
            objectName: "workspaceModeToggle"
            action: appActions.toggleMode
        }
        Compat.MenuItem {
            objectName: "appearanceToggle"
            action: appActions.toggleAppearance
        }
        Compat.MenuItem {
            action: appActions.fullScreen
            visible: appActions.fullScreenSupported
        }
    }

    Menu {
        title: qsTr("&Help")
        Compat.MenuItem { action: appActions.shortcuts }
        Compat.MenuItem { action: appActions.about }
        Compat.MenuItem {
            text: qsTr("Check for Update")
            enabled: false
        }
    }
}
