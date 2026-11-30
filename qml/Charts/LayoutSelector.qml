pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

// Shared layout selector for chart layouts. "Current layout" is the working
// state; it is kept when a saved or built-in layout is selected and restored
// when the user switches back to it.
Item {
    id: selector
    required property ChartLayout charts
    // Prefix for object names, so tests and accessibility can tell instances apart.
    property string namePrefix: "analysis"
    property string description: qsTr("Only the layout and chart settings are saved.")
    implicitWidth: row.implicitWidth
    implicitHeight: row.implicitHeight
    readonly property string capitalPrefix: selector.namePrefix.charAt(0).toUpperCase() + selector.namePrefix.slice(1)

    readonly property string currentId: selector.charts.currentPresetId
    readonly property var entries: [{id: "", name: qsTr("Current layout"), builtin: false}].concat(selector.charts.presets)
    readonly property bool selectedBuiltin: {
        const entry = selector.entries.find(function(item: var): bool { return item.id === selector.currentId; });
        return !!entry && entry.builtin === true;
    }
    readonly property bool selectedEditable: selector.currentId.length > 0 && !selector.selectedBuiltin

    function requestReset(): void {
        resetDialog.open();
    }

    function selectedIndex(): int {
        return Math.max(0, selector.entries.findIndex(function(entry: var): bool {
            return entry.id === selector.currentId;
        }));
    }

    RowLayout {
        id: row
        anchors.fill: parent
        spacing: 4
        Design.ComboBox {
            id: combo
            objectName: selector.namePrefix + "PresetSelector"
            Layout.fillWidth: true
            Layout.minimumWidth: 100
            textRole: "name"
            model: selector.entries
            currentIndex: selector.selectedIndex()
            Accessible.name: qsTr("Layout")
            onActivated: function(index: int): void {
                const id = String(selector.entries[index].id);
                if (id.length > 0)
                    selector.charts.applyPreset(id);
                else
                    selector.charts.clearPresetSelection();
                combo.currentIndex = Qt.binding(selector.selectedIndex);
            }
        }
        Design.ToolButton {
            id: actions
            objectName: selector.namePrefix + "PresetActions"
            text: "⋯"
            font.pointSize: Design.Theme.fontSizeTitle
            Accessible.name: qsTr("Layout actions")
            onPressed: menu.openerPressed()
            onClicked: menu.toggleFromOpener()
            Design.Menu {
                id: menu
                y: actions.height
                Design.MenuItem {
                    objectName: "new" + selector.capitalPrefix + "Preset"
                    text: qsTr("Save Layout As…")
                    onTriggered: {
                        nameDialog.mode = "new";
                        nameField.text = "";
                        nameDialog.open();
                    }
                }
                Design.MenuItem {
                    objectName: "update" + selector.capitalPrefix + "Preset"
                    text: qsTr("Update Selected Layout")
                    enabled: selector.selectedEditable
                    onTriggered: selector.charts.updatePreset(selector.currentId)
                }
                Design.MenuItem {
                    objectName: "rename" + selector.capitalPrefix + "Preset"
                    text: qsTr("Rename…")
                    enabled: selector.selectedEditable
                    onTriggered: {
                        nameDialog.mode = "rename";
                        nameField.text = combo.currentText;
                        nameDialog.open();
                    }
                }
                Design.MenuSeparator {}
                Design.MenuItem {
                    objectName: "reset" + selector.capitalPrefix + "Layout"
                    text: qsTr("Reset Layout…")
                    onTriggered: resetDialog.open()
                }
                Design.MenuItem {
                    objectName: "delete" + selector.capitalPrefix + "Preset"
                    text: qsTr("Delete Layout…")
                    enabled: selector.selectedEditable
                    onTriggered: deleteDialog.open()
                }
            }
        }
    }

    Design.Dialog {
        id: nameDialog
        objectName: selector.namePrefix + "PresetNameDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent ? parent.width - 32 : 420)
        property string mode: "new"
        modal: true
        title: nameDialog.mode === "new" ? qsTr("Save Layout") : qsTr("Rename Layout")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: nameField.forceActiveFocus()
        onAccepted: {
            if (nameDialog.mode === "new")
                selector.charts.savePreset(nameField.text);
            else
                selector.charts.renamePreset(selector.currentId, nameField.text);
        }
        contentItem: ColumnLayout {
            Design.Label {
                text: selector.description
                wrapMode: Text.WordWrap
                Layout.preferredWidth: 340
            }
            Design.TextField {
                id: nameField
                objectName: selector.namePrefix + "PresetName"
                Layout.fillWidth: true
                placeholderText: qsTr("Layout name")
                onAccepted: nameDialog.accept()
            }
        }
    }

    Design.Dialog {
        id: deleteDialog
        objectName: "delete" + selector.capitalPrefix + "PresetDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent ? parent.width - 32 : 420)
        modal: true
        title: qsTr("Delete layout?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: selector.charts.deletePreset(selector.currentId)
        contentItem: ColumnLayout {
            Design.Label {
                Layout.preferredWidth: 340
                text: qsTr("Delete “%1”? The shown charts remain unchanged.").arg(combo.currentText)
                wrapMode: Text.WordWrap
            }
        }
    }

    Design.Dialog {
        id: resetDialog
        objectName: selector.namePrefix + "ResetLayoutDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent ? parent.width - 32 : 420)
        modal: true
        title: qsTr("Reset layout?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: selector.charts.resetLayout()
        contentItem: ColumnLayout {
            Design.Label {
                Layout.preferredWidth: 340
                text: qsTr("Replace the current layout of this view with its default layout? Saved layouts are kept.")
                wrapMode: Text.WordWrap
            }
        }
    }
}
