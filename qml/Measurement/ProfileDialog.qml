pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../Design" as Design

Dialog {
    id: dialog
    objectName: "measurementProfileDialog"
    property var workspaceBackend: null
    property var remoteHost: null
    property string jobId: ""
    property string commandId: ""
    function openFor(job, profile) {
        jobId = job.id;
        form.openFor(profile || job.profile);
        open();
        scroll.contentY = 0;
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    title: qsTr("Procedure & limits for new measurements")
    modal: true
    background: Rectangle {
        color: Design.Theme.background
        radius: Design.Theme.radius
        border.color: Design.Theme.border
    }
    padding: 20
    width: Math.min(parent.width - 48, 540)
    height: Math.min(implicitHeight, parent.height - 48)
    contentItem: Flickable {
        id: scroll
        clip: true
        contentHeight: fields.implicitHeight
        implicitHeight: contentHeight
        ScrollBar.vertical: ScrollBar {}
        ColumnLayout {
            id: fields
            width: scroll.width
            spacing: 12
            ProfileForm {
                id: form
                Layout.fillWidth: true
                objectNamePrefix: "jobProfile/"
                profiles: dialog.workspaceBackend ? dialog.workspaceBackend.profiles : []
                metrics: dialog.workspaceBackend ? dialog.workspaceBackend.metricCatalog || [] : []
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Design.Theme.secondary
                text: qsTr("Applies to new preparations only. Existing measurements keep their original procedure, limits and source snapshots.")
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Design.Theme.danger
                visible: !!dialog.workspaceBackend && dialog.workspaceBackend.lastError.length > 0
                text: dialog.workspaceBackend ? dialog.workspaceBackend.lastError : ""
            }
            RowLayout {
                Layout.fillWidth: true
                Design.Button { text: qsTr("Cancel"); onClicked: dialog.close() }
                Item { Layout.fillWidth: true }
                Design.Button {
                    objectName: "applyMeasurementProfile"
                    text: qsTr("Apply to job")
                    enabled: form.valid && !dialog.commandId && dialog.workspaceBackend && dialog.workspaceBackend.ready
                    onClicked: {
                        if (dialog.remoteHost) {
                            dialog.commandId = dialog.remoteHost.workspaceCommand("updateJobProfile",
                                {jobId: dialog.jobId, profileId: form.profileId, assessmentRules: form.rules, rationale: form.rationale});
                            if (!dialog.commandId)
                                dialog.workspaceBackend.lastError = qsTr("Remote control is unavailable.");
                        } else if (dialog.workspaceBackend.updateJobProfile(dialog.jobId, form.profileId, form.rules, form.rationale))
                            dialog.close();
                    }
                }
            }
        }
    }
    Connections {
        target: dialog.remoteHost
        function onWorkspaceCommandFinished(id, response) {
            if (id !== dialog.commandId)
                return;
            dialog.commandId = "";
            if (response.state === "completed")
                dialog.close();
            else
                dialog.workspaceBackend.lastError = response.error || qsTr("Remote result is unknown; refresh before retrying.");
        }
    }
    onRemoteHostChanged: { commandId = ""; close(); }
}
