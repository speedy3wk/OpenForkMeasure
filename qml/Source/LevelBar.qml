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
import QtQuick
import QtQuick.Controls.Basic
import OpenForkMeasure.Design as Design

ProgressBar {
    id: levelBar
    implicitWidth: 120
    property real dBV
    property real peak
    property real yellowLevel : 0.75    //-22dB
    property real redLevel : 0.86       //-12dB
    value: (dBV + 90) / 90              //-90dB ... 0dB
    property real peakValue: (peak + 90) / 90

    contentItem: Item {

              Rectangle {
                  id: green
                  width: Math.min(levelBar.value, levelBar.yellowLevel) * parent.width
                  height: parent.height
                  radius: Design.Theme.radiusTiny
                  color: Design.Theme.meterOk
              }
              Rectangle {
                  id: yellow
                  anchors.left: green.right
                  width: (levelBar.value > levelBar.yellowLevel ? Math.min(levelBar.value, levelBar.redLevel) - levelBar.yellowLevel : 0) * parent.width
                  height: parent.height
                  radius: Design.Theme.radiusTiny
                  color: Design.Theme.meterWarn
              }
              Rectangle {
                  id: red
                  anchors.left: yellow.right
                  width: (levelBar.value > levelBar.redLevel ? levelBar.value - levelBar.redLevel : 0) * parent.width
                  height: parent.height
                  radius: Design.Theme.radiusTiny
                  color: Design.Theme.meterOver
              }

              Rectangle {
                  anchors.left: green.left
                  anchors.leftMargin: levelBar.peakValue * parent.width
                  width: 2
                  height: parent.height
                  radius: Design.Theme.radiusTiny
                  color: (levelBar.peakValue > levelBar.redLevel ? Design.Theme.meterOver : (levelBar.peakValue > levelBar.yellowLevel ? Design.Theme.meterWarn : Design.Theme.meterOk))
              }
          }
}
