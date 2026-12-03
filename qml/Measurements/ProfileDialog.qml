pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Design as Design

Design.Sheet {
    id: dialog

    required property HostProxy backend
    readonly property HostProxy workspaceBackend: backend
    property string jobId: ""

    function openFor(job: var, profile: var): void {
        jobId = job.id;
        form.openFor(profile || job.profile);
        open();
        scrollToTop();
    }

    function resetContext(): void {
        dialog.close();
    }

    objectName: "measurementProfileDialog"
    title: qsTr("Profile & Limits")
    subtitle: qsTr("Applies to new measurements in this job. Existing measurements keep their profile and limits.")
    preferredWidth: 560

    actions: [
        Design.Button {
            text: qsTr("Cancel")

            onClicked: dialog.close()
        },
        Design.Button {
            objectName: "applyMeasurementProfile"
            text: qsTr("Apply")
            highlighted: true
            enabled: form.valid && !dialog.backend.busy && dialog.backend.ready

            onClicked: {
                dialog.backend.call("updateJobProfile", {
                    jobId: dialog.jobId,
                    profileId: form.profileId,
                    assessmentRules: form.rules,
                    rationale: form.rationale
                });
            }
        }
    ]

    onBackendChanged: resetContext()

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

    Connections {
        function onRemoteHostChanged(): void {
            dialog.resetContext();
        }

        function onCommandFinished(requestId: string, operation: string, state: string, error: string, result: var): void {
            if (operation === "updateJobProfile" && StateHelpers.command(state) === Core.CommandState.Completed)
                dialog.close();
        }

        target: dialog.backend
    }
}
