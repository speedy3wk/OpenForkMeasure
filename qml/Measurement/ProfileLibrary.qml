pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../Design" as Design

Dialog {
    id: library
    objectName: "measurementProfileLibrary"
    property var workspaceBackend: null
    property var remoteHost: null
    property bool canChoose: false
    property string commandId: ""
    property string action: ""
    readonly property bool editable: !!workspaceBackend && workspaceBackend.ready &&
        (!remoteHost || remoteHost.workspaceSnapshot.profileTemplatesAvailable === true)
    signal profileSelected(var profile)
    function command(operation, args) {
        action = operation;
        commandId = remoteHost.workspaceCommand(operation, args);
        if (!commandId)
            workspaceBackend.lastError = qsTr("Remote control is unavailable.");
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    background: Rectangle {
        color: Design.Theme.background
        radius: Design.Theme.radius
        border.color: Design.Theme.border
    }
    padding: 20
    title: qsTr("Measurement profiles")
    width: Math.min(parent.width - 48, 640)
    height: Math.min(parent.height - 48, 660)
    contentItem: ColumnLayout {
        spacing: 12
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Built-in procedures are versioned and read-only. Saved custom profiles are reusable templates; editing or deleting them does not change existing jobs or measurements.")
            color: Design.Theme.secondary
        }
        Design.Button {
            objectName: "newSavedMeasurementProfile"
            text: qsTr("New custom profile")
            enabled: library.editable && !library.commandId
            onClicked: editor.openFor(null, false)
        }
        ScrollView {
            id: libraryScroll
            objectName: "measurementProfileLibraryScroll"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                width: libraryScroll.availableWidth
                spacing: 8
                Repeater {
                    model: library.workspaceBackend ? library.workspaceBackend.profiles : []
                    delegate: Design.Frame {
                        id: row
                        required property var modelData
                        Layout.fillWidth: true
                        padding: 12
                        ColumnLayout {
                            width: parent.width
                            spacing: 6
                            Design.Label {
                                Layout.fillWidth: true
                                font.bold: true
                                wrapMode: Text.WordWrap
                                text: row.modelData.name
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                color: Design.Theme.secondary
                                text: row.modelData.saved ? qsTr("Custom template / Version %1").arg(row.modelData.templateRevision) :
                                      row.modelData.id === "custom" ? qsTr("Operator-defined limits or recording without limits") :
                                      qsTr("Built-in / Revision %1 / %2").arg(row.modelData.revision).arg(row.modelData.scope)
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 8
                                Design.Button {
                                    objectName: "useMeasurementProfile_" + row.modelData.id
                                    text: qsTr("Use for job")
                                    visible: library.canChoose
                                    enabled: library.workspaceBackend && library.workspaceBackend.ready && !library.commandId
                                    onClicked: { library.profileSelected(row.modelData); library.close(); }
                                }
                                Design.Button {
                                    text: qsTr("Edit")
                                    visible: !!row.modelData.saved
                                    enabled: library.editable && !library.commandId
                                    onClicked: editor.openFor(row.modelData, false)
                                }
                                Design.Button {
                                    text: qsTr("Duplicate")
                                    visible: !!row.modelData.saved || row.modelData.id === "custom"
                                    enabled: library.editable && !library.commandId
                                    onClicked: editor.openFor(row.modelData, true)
                                }
                                Design.Button {
                                    text: qsTr("Delete")
                                    visible: !!row.modelData.saved
                                    enabled: library.editable && !library.commandId
                                    onClicked: { deletion.profileId = row.modelData.id; deletion.profileName = row.modelData.name; deletion.open(); }
                                }
                            }
                        }
                    }
                }
            }
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: library.workspaceBackend && library.workspaceBackend.lastError.length > 0
            text: library.workspaceBackend ? library.workspaceBackend.lastError : ""
            color: Design.Theme.danger
        }
        Design.Button { text: qsTr("Done"); onClicked: library.close() }
    }
    Dialog {
        id: editor
        objectName: "savedMeasurementProfileEditor"
        property string profileId: ""
        function openFor(profile, duplicate) {
            profileId = profile && profile.saved && !duplicate ? profile.id : "";
            name.text = profile && profile.saved ? profile.name + (duplicate ? qsTr(" copy") : "") : "";
            form.openFor(profile);
            open();
            editorScroll.contentY = 0;
            name.forceActiveFocus();
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 540)
        height: Math.min(implicitHeight, parent.height - 48)
        modal: true
        padding: 20
        title: profileId ? qsTr("Edit custom profile") : qsTr("Save custom profile")
        background: Rectangle {
            color: Design.Theme.background
            radius: Design.Theme.radius
            border.color: Design.Theme.border
        }
        contentItem: Flickable {
            id: editorScroll
            objectName: "savedMeasurementProfileScroll"
            clip: true
            contentHeight: editorFields.implicitHeight
            implicitHeight: contentHeight
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: editorFields
                width: editorScroll.width
                spacing: 12
                Design.TextField {
                    id: name
                    objectName: "savedMeasurementProfileName"
                    Layout.fillWidth: true
                    maximumLength: 200
                    placeholderText: qsTr("Profile name")
                    Accessible.name: placeholderText
                }
                ProfileForm {
                    id: form
                    Layout.fillWidth: true
                    objectNamePrefix: "templateProfile/"
                    profiles: library.workspaceBackend ? library.workspaceBackend.profiles : []
                    metrics: library.workspaceBackend ? library.workspaceBackend.metricCatalog || [] : []
                    customOnly: true
                }
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: library.workspaceBackend ? library.workspaceBackend.lastError : ""
                    visible: text.length > 0
                    color: Design.Theme.danger
                }
                RowLayout {
                    Layout.fillWidth: true
                    Design.Button { text: qsTr("Cancel"); onClicked: editor.close() }
                    Item { Layout.fillWidth: true }
                    Design.Button {
                        objectName: "saveMeasurementProfileTemplate"
                        text: qsTr("Save profile")
                        enabled: form.valid && name.text.trim().length > 0 && !library.commandId &&
                                 library.editable
                        onClicked: {
                            if (library.remoteHost)
                                library.command("saveProfile", {name: name.text, assessmentRules: form.rules,
                                    rationale: form.rationale, profileId: editor.profileId});
                            else if (library.workspaceBackend.saveProfile(name.text, form.rules, form.rationale, editor.profileId))
                                editor.close();
                        }
                    }
                }
            }
        }
    }
    Dialog {
        id: deletion
        property string profileId: ""
        property string profileName: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent.width - 48, 480)
        implicitHeight: 320
        height: Math.min(parent.height - 48, implicitHeight)
        title: qsTr("Delete saved profile?")
        background: Rectangle {
            color: Design.Theme.background
            radius: Design.Theme.radius
            border.color: Design.Theme.border
        }
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: ScrollView {
            id: deletionScroll
            clip: true
            contentWidth: availableWidth
            Design.Label {
                width: deletionScroll.availableWidth
                wrapMode: Text.WordWrap
                text: qsTr("Remove \"%1\" from the profile library? Existing jobs and measurements keep their snapshots.").arg(deletion.profileName)
            }
        }
        onAccepted: {
            if (library.remoteHost)
                library.command("deleteProfile", {profileId: profileId});
            else
                library.workspaceBackend.deleteProfile(profileId);
        }
    }
    Connections {
        target: library.remoteHost
        function onWorkspaceCommandFinished(id, response) {
            if (id !== library.commandId)
                return;
            library.commandId = "";
            if (response.state !== "completed")
                library.workspaceBackend.lastError = response.error || qsTr("Remote result is unknown; refresh before retrying.");
            else if (library.action === "saveProfile")
                editor.close();
        }
    }
    onRemoteHostChanged: {
        commandId = "";
        if (editor) editor.close();
        if (deletion) deletion.close();
        close();
    }
}
