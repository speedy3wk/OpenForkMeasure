pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

Sheet {
    id: dialog
    objectName: "measurementProfileDialog"
    property var workspaceBackend: null
    property var remoteHost: null
    property string jobId: ""
    property string commandId: ""
    function openFor(job: var, profile: var): void {
        jobId = job.id;
        form.openFor(profile || job.profile);
        open();
        scrollToTop();
    }
    title: qsTr("Procedure & Limits")
    subtitle: qsTr("Applies to new measurements in this job. Existing measurements keep their procedure and limits.")
    preferredWidth: 560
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
        color: Design.Theme.danger
        visible: !!dialog.workspaceBackend && dialog.workspaceBackend.lastError.length > 0
        text: dialog.workspaceBackend ? dialog.workspaceBackend.lastError : ""
    }
    actions: [
        Design.Button { text: qsTr("Cancel"); onClicked: dialog.close() },
        Design.Button {
            objectName: "applyMeasurementProfile"
            text: qsTr("Apply")
            highlighted: true
            enabled: form.valid && !dialog.commandId && !!dialog.workspaceBackend && dialog.workspaceBackend.ready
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
    ]
    Connections {
        target: dialog.remoteHost
        function onWorkspaceCommandFinished(id: string, response: var): void {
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
