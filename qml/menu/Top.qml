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
import QtQuick
import QtQuick.Controls
import QtQml.Models
import QtQuick.Controls.Material
import OpenForkMeasure

MenuBar {
    id: menuBar;

    Menu {
        title: qsTr("&File")
        ActionMenuItem { action: appActions.newProject }
        ActionMenuItem { action: appActions.openProject }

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
                ActionMenuItem {
                    text: model.fileName
                    onTriggered: sourceList.load(model.url)
                }
                onObjectAdded: function(index, object) { recentFilesMenu.insertItem(index, object); }
                onObjectRemoved: function(index, object) { recentFilesMenu.removeItem(object); }
            }

            MenuSeparator {
                visible: recentFilesModel.count > 0
            }

            ActionMenuItem {
                text: qsTr("Clear Menu")
                enabled: recentFilesModel.count > 0
                onTriggered: recentFilesModel.clear()
            }
        }
        ActionMenuItem { action: appActions.saveProject }
        ActionMenuItem { action: appActions.importData }
        MenuSeparator {}
        ActionMenuItem { action: appActions.settings }
        ActionMenuItem { action: appActions.quit }
    }
    Menu {
        title: qsTr("&Analysis")
        ActionMenuItem { action: appActions.addMeasurement }
        ActionMenuItem { action: appActions.addMath }
        ActionMenuItem { action: appActions.addStandardLine }
        ActionMenuItem { action: appActions.addFilter }
        ActionMenuItem { action: appActions.addEqualizer }
        ActionMenuItem { action: appActions.addWindowing }
        ActionMenuItem { action: appActions.addGroup }
        MenuSeparator {}
        ActionMenuItem { action: appActions.storeAll }
        ActionMenuItem { action: appActions.resetAverages }
        MenuSeparator {}
        ActionMenuItem { action: appActions.toggleTarget }
        ActionMenuItem { action: appActions.layout1 }
        ActionMenuItem { action: appActions.layout2 }
        ActionMenuItem { action: appActions.layout3 }
        ActionMenuItem { action: appActions.equalHeights }
        MenuSeparator {}
        ActionMenuItem { action: appActions.calculator }
    }
    Menu {
        title: qsTr("&Measurements")
        ActionMenuItem { action: appActions.recording }
        ActionMenuItem { action: appActions.newWindow }
    }
    Menu {
        title: qsTr("&View")
        ActionMenuItem {
            objectName: "workspaceModeToggle"
            action: appActions.toggleMode
        }
        ActionMenuItem {
            objectName: "appearanceToggle"
            action: appActions.toggleAppearance
        }
        ActionMenuItem {
            action: appActions.fullScreen
            visible: appActions.fullScreenSupported
        }
    }

    Menu {
        title: qsTr("&Help")
        ActionMenuItem { action: appActions.shortcuts }
        ActionMenuItem { action: appActions.about }
        ActionMenuItem {
            text: qsTr("Check for Update")
            enabled: false
        }
    }
}
