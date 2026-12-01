pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Design as Design

Design.Sheet {
    id: dialog
    objectName: "measurementProfileDialog"
    required property WorkspaceProxy backend
    readonly property WorkspaceProxy workspaceBackend: backend
    property string jobId: ""
    property string pendingRequestId: ""
    function openFor(job: var, profile: var): void {
        jobId = job.id;
        form.openFor(profile || job.profile);
        open();
        scrollToTop();
    }
    title: qsTr("Profile & Limits")
    subtitle: qsTr("Applies to new measurements in this job. Existing measurements keep their profile and limits.")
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
        visible: dialog.workspaceBackend !== null && dialog.workspaceBackend.lastError.length > 0
        text: dialog.workspaceBackend ? dialog.workspaceBackend.lastError : ""
    }
    actions: [
        Design.Button { text: qsTr("Cancel"); onClicked: dialog.close() },
        Design.Button {
            objectName: "applyMeasurementProfile"
            text: qsTr("Apply")
            highlighted: true
            enabled: form.valid && !dialog.pendingRequestId && dialog.backend.ready
            onClicked: {
                if (dialog.backend.remote) {
                    dialog.backend.updateJobProfile(dialog.jobId, form.profileId, form.rules, form.rationale);
                    dialog.pendingRequestId = dialog.backend.lastRequestId;
                } else if (dialog.backend.updateJobProfile(dialog.jobId, form.profileId, form.rules, form.rationale)) {
                    dialog.close();
                }
            }
        }
    ]
    Connections {
        target: dialog.backend
        function onRemoteHostChanged(): void { dialog.resetContext(); }
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (requestId !== dialog.pendingRequestId)
                return;
            dialog.pendingRequestId = "";
            if (StateHelpers.command(state) === Core.CommandState.Completed)
                dialog.close();
        }
    }
    function resetContext(): void {
        dialog.pendingRequestId = "";
        dialog.close();
    }
    onBackendChanged: resetContext()
}
