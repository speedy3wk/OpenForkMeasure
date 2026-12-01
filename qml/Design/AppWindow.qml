/**
 *  OFM
 *  Copyright (C) 2026  OpenForkMeasure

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
import QtQuick.Controls.Basic as Basic

// Base of every application window: theme colors and the control palette.
Basic.ApplicationWindow {
    topPadding: Theme.touchPrimary ? SafeArea.margins.top : 0
    leftPadding: Theme.touchPrimary ? SafeArea.margins.left : 0
    rightPadding: Theme.touchPrimary ? SafeArea.margins.right : 0
    bottomPadding: Theme.touchPrimary ? SafeArea.margins.bottom : 0
    color: Theme.background
    palette.windowText: Theme.foreground
    palette.text: Theme.foreground
    palette.buttonText: Theme.foreground
    palette.window: Theme.surface
    palette.button: Theme.surface
    palette.base: Theme.background
    palette.mid: Theme.border
    palette.highlight: Theme.accent
}
