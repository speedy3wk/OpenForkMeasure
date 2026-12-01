/**
 *  OpenForkMeasure
 *  Copyright (C) 2026  OpenForkMeasure contributors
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

import QtCore
import QtQuick.Dialogs
import OpenForkMeasure

FileDialog {
    id: dialog
    property VariableChart captureTarget: null

    fileMode: FileDialog.SaveFile
    title: qsTr("Please choose a file's name")
    currentFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
    defaultSuffix: "png"
    onAccepted: {
        if (dialog.captureTarget !== null) {
            const target = dialog.captureTarget;
            target.grabToImage(function(result: var): void {
                result.saveToFile(target.urlForGrab(dialog.selectedFile));
            });
        }
    }
}
