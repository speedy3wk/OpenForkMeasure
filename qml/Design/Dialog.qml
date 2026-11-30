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
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic
import OpenForkMeasure.Design as Design

// Modal dialog on the themed surface with the sheet header and action bar.
// `standardButtons` keeps its Basic.Dialog flag values; the footer draws the
// matching themed buttons and routes them to accept()/reject().
Basic.Dialog {
    id: dialogRoot
    property bool destructive: false
    // Only the standard buttons this application uses are drawn; the flags
    // still come from Basic.Dialog so accepted/rejected keep their meaning.
    readonly property bool hasStandardButtons: (dialogRoot.standardButtons &
        (Basic.Dialog.Ok | Basic.Dialog.Yes | Basic.Dialog.Cancel | Basic.Dialog.No |
         Basic.Dialog.Close)) !== 0
    modal: true
    padding: Design.Theme.spacingXLarge
    topPadding: 0
    header: Item {
        implicitHeight: titleLabel.implicitHeight + 2 * Design.Theme.spacingXLarge
        Design.Label {
            id: titleLabel
            anchors.fill: parent
            anchors.margins: Design.Theme.spacingXLarge
            text: dialogRoot.title
            visible: text.length > 0
            font.pointSize: Math.max(Design.Theme.fontSizeTitle, Design.Theme.fontSizeBody * 1.15)
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
            Accessible.role: Accessible.Heading
        }
    }
    footer: Item {
        implicitHeight: dialogRoot.hasStandardButtons ?
                        actionRow.implicitHeight + 2 * Design.Theme.spacingXLarge : 0
        Design.ActionBar {
            id: actionRow
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.rightMargin: Design.Theme.spacingXLarge
            anchors.bottomMargin: Design.Theme.spacingXLarge
            availableWidth: dialogRoot.width - 2 * Design.Theme.spacingXLarge
            // Rejective actions first, the accepting one last.
            Design.Button {
                objectName: "standardDialogButtonCancel"
                visible: dialogRoot.standardButtons & Basic.Dialog.Cancel
                text: qsTr("Cancel")
                onClicked: dialogRoot.reject()
            }
            Design.Button {
                objectName: "standardDialogButtonNo"
                visible: dialogRoot.standardButtons & Basic.Dialog.No
                text: qsTr("No")
                onClicked: dialogRoot.reject()
            }
            Design.Button {
                objectName: "standardDialogButtonClose"
                visible: dialogRoot.standardButtons & Basic.Dialog.Close
                text: qsTr("Close")
                onClicked: dialogRoot.reject()
            }
            Design.Button {
                objectName: "standardDialogButtonYes"
                visible: dialogRoot.standardButtons & Basic.Dialog.Yes
                text: qsTr("Yes")
                highlighted: true
                destructive: dialogRoot.destructive
                onClicked: dialogRoot.accept()
            }
            Design.Button {
                objectName: "standardDialogButtonOk"
                visible: dialogRoot.standardButtons & Basic.Dialog.Ok
                text: qsTr("OK")
                highlighted: true
                destructive: dialogRoot.destructive
                onClicked: dialogRoot.accept()
            }
        }
    }
    background: Rectangle {
        radius: Design.Theme.radiusXLarge
        color: Design.Theme.raised
        border.color: Design.Theme.border
    }
}
