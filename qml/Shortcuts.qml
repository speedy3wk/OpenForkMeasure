/**
 *  OSM
 *  Copyright (C) 2020  Pavel Smokotnin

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
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Design as Design

// Keyboard shortcut editor. All bindings come from, and are stored in, the ShortcutRegistry.
Design.Popup {
    id: popup
    objectName: "shortcutEditor"
    modal: true
    focus: true
    padding: 20
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    width: Math.min(680, (parent ? parent.width : 680) - 40)
    height: Math.min(720, (parent ? parent.height : 720) - 40)

    property string recordingId: ""
    property string pendingId: ""
    property string pendingSequence: ""
    property string message: ""
    property bool messageIsError: false

    readonly property var filteredActions: {
        const query = search.text.trim().toLowerCase();
        const actions = ShortcutRegistry.actions;
        const result = [];
        for (let i = 0; i < actions.length; ++i) {
            const action = actions[i];
            if (!query || action.title.toLowerCase().includes(query) ||
                action.group.toLowerCase().includes(query) ||
                action.text.toLowerCase().includes(query))
                result.push(action);
        }
        return result;
    }

    function startRecording(id: string): void {
        recordingId = id;
        pendingId = "";
        pendingSequence = "";
        messageIsError = false;
        message = qsTr("Press the new shortcut for “%1”. Esc cancels.").arg(ShortcutRegistry.title(id));
        capture.forceActiveFocus();
    }
    function stopRecording(): void {
        recordingId = "";
        list.forceActiveFocus();
    }
    function apply(id: string, sequence: var): void {
        ShortcutRegistry.assign(id, sequence);
        pendingId = "";
        pendingSequence = "";
        messageIsError = false;
        message = qsTr("“%1” now uses %2.").arg(
            ShortcutRegistry.title(id), ShortcutRegistry.displayText(sequence));
        stopRecording();
    }
    function record(sequence: var): void {
        const id = recordingId;
        const error = ShortcutRegistry.validate(sequence);
        if (error) {
            messageIsError = true;
            message = error;
            return;
        }
        const other = ShortcutRegistry.conflict(id, sequence);
        if (other) {
            pendingId = id;
            pendingSequence = sequence;
            messageIsError = true;
            message = qsTr("%1 is already used by “%2”.").arg(
                ShortcutRegistry.displayText(sequence), ShortcutRegistry.title(other));
            stopRecording();
            return;
        }
        apply(id, sequence);
    }

    onOpened: {
        message = "";
        search.text = "";
        list.forceActiveFocus();
    }
    onClosed: {
        recordingId = "";
        pendingId = "";
    }

    background: Rectangle {
        color: Design.Theme.surface
        border.color: Design.Theme.border
        radius: Design.Theme.radius
    }

    Item {
        id: capture
        objectName: "shortcutCapture"
        // Accepting the override delivers the key here instead of triggering an application shortcut.
        Keys.onShortcutOverride: function(event) { event.accepted = popup.recordingId !== ""; }
        Keys.onPressed: function(event) {
            if (!popup.recordingId)
                return;
            event.accepted = true;
            if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier) {
                popup.message = "";
                popup.stopRecording();
                return;
            }
            const sequence = ShortcutRegistry.sequenceFromKey(event.key, event.modifiers);
            if (sequence)
                popup.record(sequence);
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Design.Label {
                text: qsTr("Keyboard Shortcuts")
                font.pointSize: Design.Theme.fontSizeHeading
                font.weight: Font.DemiBold
                color: Design.Theme.foreground
            }
            Item { Layout.fillWidth: true }
            Design.Button {
                objectName: "resetAllShortcuts"
                text: qsTr("Reset All")
                onClicked: {
                    ShortcutRegistry.resetAll();
                    popup.pendingId = "";
                    popup.messageIsError = false;
                    popup.message = qsTr("All shortcuts were reset to their defaults.");
                }
            }
            Design.Button {
                text: qsTr("Close")
                onClicked: popup.close()
            }
        }

        Design.SearchField {
            id: search
            objectName: "shortcutSearch"
            Layout.fillWidth: true
            placeholderText: qsTr("Search actions or keys")
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: popup.filteredActions
            spacing: 2
            ScrollBar.vertical: ScrollBar {}
            section.property: "group"
            section.delegate: Design.Label {
                required property string section
                width: ListView.view.width
                topPadding: 12
                bottomPadding: 4
                text: section
                font.weight: Font.DemiBold
                color: Design.Theme.secondary
            }
            delegate: Rectangle {
                id: row
                required property shortcutAction modelData
                readonly property bool recording: popup.recordingId === modelData.id
                width: ListView.view.width
                implicitHeight: rowLayout.implicitHeight + 8
                radius: Design.Theme.radiusMedium
                color: recording ? Design.Theme.selection : "transparent"

                RowLayout {
                    id: rowLayout
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 4
                    spacing: 8
                    Design.Label {
                        Layout.fillWidth: true
                        text: row.modelData.title
                        elide: Text.ElideRight
                        color: Design.Theme.foreground
                    }
                    Design.Button {
                        objectName: "shortcut_" + row.modelData.id
                        Layout.preferredWidth: 150
                        checkable: false
                        checked: row.recording
                        text: row.recording ? qsTr("Press keys…") : row.modelData.text || qsTr("None")
                        font.italic: !row.recording && !row.modelData.text
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("Click to record a new shortcut")
                        onClicked: row.recording ? popup.stopRecording() : popup.startRecording(row.modelData.id)
                    }
                    Design.ToolButton {
                        text: "\u2715"
                        enabled: row.modelData.sequences.length > 0
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("Remove shortcut")
                        onClicked: {
                            ShortcutRegistry.clear(row.modelData.id);
                            popup.stopRecording();
                        }
                    }
                    Design.ToolButton {
                        text: "\u21BA"
                        enabled: row.modelData.overridden
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: row.modelData.defaultText ? qsTr("Reset to %1").arg(row.modelData.defaultText) :
                                                                   qsTr("Reset to no shortcut")
                        onClicked: {
                            ShortcutRegistry.reset(row.modelData.id);
                            popup.stopRecording();
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: popup.message.length > 0
            spacing: 12
            Design.Label {
                objectName: "shortcutMessage"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: popup.message
                color: popup.messageIsError ? Design.Theme.danger : Design.Theme.secondary
            }
            Design.Button {
                objectName: "replaceShortcut"
                visible: popup.pendingId !== ""
                highlighted: true
                text: qsTr("Replace")
                onClicked: popup.apply(popup.pendingId, popup.pendingSequence)
            }
            Design.Button {
                visible: popup.pendingId !== ""
                text: qsTr("Cancel")
                onClicked: {
                    popup.pendingId = "";
                    popup.message = "";
                }
            }
        }

        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pointSize: Design.Theme.fontSizeCaption
            color: Design.Theme.secondary
            text: qsTr("Analysis shortcuts only work in Analysis, measurement shortcuts only in Measurements. Starting or stopping a recording always asks for confirmation.")
        }
    }
}
