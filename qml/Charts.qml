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
import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.3
import "elements" as Elements

Item {
    id: chartsLayout
    property int count: applicationSettings.value("layout/charts/count", 1)
    property bool completed: false

    Timer {
        id: chartSaveTimer
        interval: 200
        onTriggered: chartsLayout.saveHeights()
    }

    Component.onCompleted: completed = true
    onCountChanged: {
        if (completed) {
            updateCount()
        }
    }

    function autoHeight() {
        const panelHeight = Math.max(sv.minimunHeight, chartsLayout.height / count);
        first.SplitView.preferredHeight = panelHeight;
        second.SplitView.preferredHeight = panelHeight;
        third.SplitView.preferredHeight = panelHeight;
        Qt.callLater(saveHeights);
    }

    function saveHeights() {
        if (first.height > 0) applicationSettings.setValue("layout/charts/1/height", first.height);
        if (second.visible && second.height > 0) applicationSettings.setValue("layout/charts/2/height", second.height);
        if (third.visible && third.height > 0) applicationSettings.setValue("layout/charts/3/height", third.height);
    }

    function updateCount() {
        applicationSettings.setValue("layout/charts/count", count)
        Qt.callLater(autoHeight)
    }

    SplitView {
        id: sv
        anchors.fill: parent
        orientation: Qt.Vertical
        readonly property int minimunHeight: 100

         Chart {
             id: first
             SplitView.minimumHeight: sv.minimunHeight
             SplitView.preferredHeight: applicationSettings.value("layout/charts/1/height", sv.minimunHeight)
             SplitView.fillHeight: chartsLayout.count === 1
             onHeightChanged: if (chartsLayout.completed) chartSaveTimer.restart()
             type: applicationSettings.value("layout/charts/1/type", "Spectrum")
             onTypeChanged: applicationSettings.setValue("layout/charts/1/type", type)

             Component.onCompleted: {
                 settings = applicationSettings.getGroup("layout/charts/1");
             }
         }

         Chart {
             id: second
             visible: chartsLayout.count > 1
             SplitView.minimumHeight: sv.minimunHeight
             SplitView.preferredHeight: applicationSettings.value("layout/charts/2/height", sv.minimunHeight)
             SplitView.fillHeight: chartsLayout.count === 2
             onHeightChanged: if (chartsLayout.completed) chartSaveTimer.restart()
             type: applicationSettings.value("layout/charts/2/type", "Spectrum")
             onTypeChanged: applicationSettings.setValue("layout/charts/2/type", type)

             Component.onCompleted: {
                 settings = applicationSettings.getGroup("layout/charts/2");
             }
         }

         Chart {
             id: third
             visible: chartsLayout.count > 2
             SplitView.minimumHeight: sv.minimunHeight
             SplitView.preferredHeight: applicationSettings.value("layout/charts/3/height", sv.minimunHeight)
             SplitView.fillHeight: chartsLayout.count === 3
             onHeightChanged: if (chartsLayout.completed) chartSaveTimer.restart()
             type: applicationSettings.value("layout/charts/3/type", "Spectrum")
             onTypeChanged: applicationSettings.setValue("layout/charts/3/type", type)

             Component.onCompleted: {
                 settings = applicationSettings.getGroup("layout/charts/3");
             }
         }

         handle: Elements.ResizeHandle {
             TapHandler {
                 acceptedButtons: Qt.LeftButton
                 onDoubleTapped: chartsLayout.autoHeight()
             }
         }
     }

}
