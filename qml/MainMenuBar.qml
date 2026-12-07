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
import OpenForkMeasure.Design as Design
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQml.Models
import OpenForkMeasure

Design.MenuBar {
    id: menuBar

    required property AppActions actions
    required property FileDialog projectOpenDialog
    required property FileDialog projectSaveDialog

    Design.Menu {
        title: qsTr("&File")

        ActionMenuItem {
            action: menuBar.actions.newProject
        }

        ActionMenuItem {
            action: menuBar.actions.openProject
        }

        Design.Menu {
            id: recentFilesMenu

            title: qsTr("Recent Projects")

            RecentFilesModel {
                id: recentFilesModel

                settings: ApplicationSettings.getGroup("recentFiles")

                onProjectFolderChanged: {
                    let folder = recentFilesModel.projectFolder();
                    if (folder) {
                        menuBar.projectOpenDialog.currentFolder = folder;
                        menuBar.projectSaveDialog.currentFolder = folder;
                    }
                }
            }

            Connections {
                function onLoaded(url: url): void {
                    recentFilesModel.addUrl(url);
                }

                target: Sources
            }

            Connections {
                function onAccepted() {
                    recentFilesModel.storeProjectFolder(menuBar.projectSaveDialog.selectedFile);
                }

                target: menuBar.projectSaveDialog
            }

            Connections {
                function onAccepted() {
                    recentFilesModel.storeProjectFolder(menuBar.projectOpenDialog.selectedFile);
                }

                target: menuBar.projectOpenDialog
            }

            Instantiator {
                model: recentFilesModel

                onObjectAdded: function (index, object) {
                    recentFilesMenu.insertItem(index, object);
                }
                onObjectRemoved: function (index, object) {
                    recentFilesMenu.removeItem(object);
                }

                ActionMenuItem {
                    id: recentItem

                    required property string fileName
                    required property url url

                    objectName: "recentProjectItem"
                    text: recentItem.fileName

                    onTriggered: Sources.load(recentItem.url)
                }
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

        ActionMenuItem {
            action: menuBar.actions.saveProject
        }

        ActionMenuItem {
            action: menuBar.actions.importData
        }

        MenuSeparator {
        }

        ActionMenuItem {
            action: menuBar.actions.settings
        }

        ActionMenuItem {
            action: menuBar.actions.quit
        }
    }

    Design.Menu {
        title: qsTr("&Analysis")

        ActionMenuItem {
            action: menuBar.actions.addInput
        }

        ActionMenuItem {
            action: menuBar.actions.addMath
        }

        ActionMenuItem {
            action: menuBar.actions.addStandardLine
        }

        ActionMenuItem {
            action: menuBar.actions.addFilter
        }

        ActionMenuItem {
            action: menuBar.actions.addEqualizer
        }

        ActionMenuItem {
            action: menuBar.actions.addWindowing
        }

        ActionMenuItem {
            action: menuBar.actions.addGroup
        }

        MenuSeparator {
        }

        ActionMenuItem {
            action: menuBar.actions.storeAll
        }

        ActionMenuItem {
            action: menuBar.actions.resetAverages
        }

        MenuSeparator {
        }

        ActionMenuItem {
            action: menuBar.actions.toggleTarget
        }

        ActionMenuItem {
            action: menuBar.actions.layout1
        }

        ActionMenuItem {
            action: menuBar.actions.layout2
        }

        ActionMenuItem {
            action: menuBar.actions.layout3
        }

        ActionMenuItem {
            action: menuBar.actions.equalHeights
        }

        MenuSeparator {
        }

        ActionMenuItem {
            action: menuBar.actions.calculator
        }

        MenuSeparator {
        }

        ActionMenuItem {
            action: menuBar.actions.newAnalysisWindow
        }
    }

    Design.Menu {
        title: qsTr("&Measurements")

        ActionMenuItem {
            action: menuBar.actions.recording
        }

        ActionMenuItem {
            action: menuBar.actions.newMeasurementsWindow
        }
    }

    Design.Menu {
        title: qsTr("&View")

        ActionMenuItem {
            objectName: "workspaceModeToggle"
            action: menuBar.actions.toggleMode
        }

        ActionMenuItem {
            objectName: "appearanceToggle"
            action: menuBar.actions.toggleAppearance
        }

        ActionMenuItem {
            objectName: "resetLayoutAction"
            action: menuBar.actions.resetLayout
        }

        ActionMenuItem {
            action: menuBar.actions.fullScreen
            visible: menuBar.actions.fullScreenSupported
        }
    }

    Design.Menu {
        title: qsTr("&Help")

        ActionMenuItem {
            action: menuBar.actions.shortcuts
        }

        ActionMenuItem {
            action: menuBar.actions.about
        }

        ActionMenuItem {
            text: qsTr("Check for Update")
            enabled: false
        }
    }
}
