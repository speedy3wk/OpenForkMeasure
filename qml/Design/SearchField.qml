/**
 *  OFM
 *  Copyright (C) 2026  OpenForkMeasure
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
import QtQuick.Controls.Basic as Basic

Basic.SearchField {
    id: control

    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    implicitHeight: Theme.controlHeight + 2 * Theme.touchInset
    leftPadding: Theme.spacingMedium + searchIndicator.implicitIndicatorWidth
    rightPadding: Theme.spacingMedium + clearIndicator.implicitIndicatorWidth
    font.features: Theme.tabularFigures
    activeFocusOnTab: true
    Accessible.role: Accessible.EditableText
    Accessible.name: placeholderText

    background: Rectangle {
        radius: Theme.radiusMedium
        color: control.enabled ? Theme.background : Theme.surface
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? Theme.borderWidthFocus : Theme.borderWidth
    }
}
