pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Design as Design

Design.Sheet {
    id: library

    required property WorkspaceProxy backend
    readonly property WorkspaceProxy workspaceBackend: backend
    property bool canChoose: false
    property string pendingRequestId: ""
    property string action: ""
    readonly property list<profile> profiles: workspaceBackend ? workspaceBackend.profiles : []
    readonly property list<profile> builtInProfiles: profiles.filter(function (entry: profile): bool {
        return !entry.saved;
    })
    readonly property list<profile> savedProfiles: profiles.filter(function (entry: profile): bool {
        return entry.saved;
    })
    readonly property bool editable: backend.ready && backend.profileTemplatesAvailable

    signal profileSelected(var profile)

    function command(operation: string, args: var): void {
        action = operation;
        pendingRequestId = backend.call(operation, args);
    }

    function resetContext(): void {
        library.pendingRequestId = "";
        editor.close();
        deletion.close();
        library.close();
    }

    objectName: "measurementProfileLibrary"
    title: qsTr("Profiles")
    subtitle: qsTr("Built-in profiles are fixed. Custom profiles are reusable templates; changing them never alters existing jobs or measurements.")
    preferredWidth: 600
    scrollObjectName: "measurementProfileLibraryScroll"

    actions: [
        Design.Button {
            text: qsTr("Done")
            highlighted: true

            onClicked: library.close()
        }
    ]

    onBackendChanged: resetContext()

    ProfileCaption {
        id: captions

        metrics: library.workspaceBackend ? library.workspaceBackend.metricCatalog || [] : []
    }

    Design.SectionHeader {
        text: qsTr("Built-in")
    }

    Design.Card {
        Repeater {
            model: library.builtInProfiles

            delegate: ProfileRow {
            }
        }
    }

    Design.SectionHeader {
        Layout.topMargin: 6
        text: qsTr("Custom")

        Design.ToolButton {
            objectName: "newSavedMeasurementProfile"
            text: qsTr("New Profile…")
            enabled: library.editable && !library.pendingRequestId

            onClicked: editor.openFor(({}), false)
        }
    }

    Design.Card {
        Design.Label {
            Layout.fillWidth: true
            Layout.topMargin: 10
            Layout.bottomMargin: 10
            visible: library.savedProfiles.length === 0
            text: qsTr("Save limits you use often as a profile.")
            color: Design.Theme.secondary
            wrapMode: Text.WordWrap
        }

        Repeater {
            model: library.savedProfiles

            delegate: ProfileRow {
            }
        }
    }

    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        visible: library.workspaceBackend !== null && library.workspaceBackend.lastError.length > 0
        text: library.workspaceBackend ? library.workspaceBackend.lastError : ""
        color: Design.Theme.danger
    }

    Design.Sheet {
        id: editor

        property string profileId: ""

        function openFor(entry: profile, duplicate: bool): void {
            profileId = entry && entry.saved && !duplicate ? entry.id : "";
            name.text = entry && entry.saved ? entry.name + (duplicate ? qsTr(" copy") : "") : "";
            form.openFor(entry);
            open();
            scrollToTop();
            name.forceActiveFocus();
        }

        objectName: "savedMeasurementProfileEditor"
        title: profileId ? qsTr("Edit Profile") : qsTr("New Profile")
        preferredWidth: 560
        scrollObjectName: "savedMeasurementProfileScroll"

        actions: [
            Design.Button {
                text: qsTr("Cancel")

                onClicked: editor.close()
            },
            Design.Button {
                objectName: "saveMeasurementProfileTemplate"
                text: qsTr("Save")
                highlighted: true
                enabled: form.valid && name.text.trim().length > 0 && !library.pendingRequestId && library.editable

                onClicked: {
                    if (library.backend.remote) {
                        library.command("saveProfile", {
                            name: name.text,
                            assessmentRules: form.rules,
                            rationale: form.rationale,
                            profileId: editor.profileId
                        });
                    } else if (library.backend.saveProfile(name.text, form.rules, form.rationale, editor.profileId)) {
                        editor.close();
                    }
                }
            }
        ]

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
            profiles: library.profiles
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
    }

    Design.ConfirmationDialog {
        id: deletion

        property string profileId: ""

        title: qsTr("Delete Profile?")
        confirmText: qsTr("Delete")
        destructive: true

        onAccepted: {
            if (library.backend.remote)
                library.command("deleteProfile", {
                    profileId: profileId
                });
            else
                library.backend.deleteProfile(profileId);
        }
    }

    Connections {
        function onRemoteHostChanged(): void {
            library.resetContext();
        }

        function onCommandFinished(requestId: string, operation: string, state: string, error: string, result: var): void {
            if (requestId !== library.pendingRequestId)
                return;
            library.pendingRequestId = "";
            if (StateHelpers.command(state) === Core.CommandState.Completed && library.action === "saveProfile")
                editor.close();
        }

        target: library.backend
    }

    component ProfileRow: ColumnLayout {
        id: row

        required property profile modelData
        required property int index

        Layout.fillWidth: true
        spacing: 0

        Design.Divider {
            visible: row.index > 0
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 8
            Layout.bottomMargin: 8
            spacing: 8

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Design.Label {
                    Layout.fillWidth: true
                    text: row.modelData.name
                    font.weight: Font.DemiBold
                    wrapMode: Text.WordWrap
                }

                Design.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: captions.caption(row.modelData)
                    color: Design.Theme.secondary
                    font.pointSize: Design.Theme.fontSizeBody
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
            }

            Design.Button {
                objectName: "useMeasurementProfile_" + row.modelData.id
                text: qsTr("Use")
                visible: library.canChoose
                enabled: library.backend.ready && !library.pendingRequestId

                onClicked: {
                    library.profileSelected(row.modelData);
                    library.close();
                }
            }

            Item {
                visible: !more.visible
                implicitWidth: more.implicitWidth
            }

            Design.ToolButton {
                id: more

                text: "⋯"
                font.pointSize: Design.Theme.fontSizeTitle
                visible: row.modelData.saved || row.modelData.id === "custom"
                enabled: library.editable && !library.pendingRequestId
                Accessible.name: qsTr("Actions for %1").arg(row.modelData.name)

                onPressed: rowMenu.openerPressed()
                onClicked: rowMenu.toggleFromOpener()

                Design.Menu {
                    id: rowMenu

                    y: more.height

                    Design.MenuItem {
                        text: qsTr("Edit…")
                        visible: row.modelData.saved
                        height: visible ? implicitHeight : 0

                        onTriggered: editor.openFor(row.modelData, false)
                    }

                    Design.MenuItem {
                        text: qsTr("Duplicate…")

                        onTriggered: editor.openFor(row.modelData, true)
                    }

                    Design.MenuItem {
                        text: qsTr("Delete…")
                        visible: row.modelData.saved
                        height: visible ? implicitHeight : 0

                        onTriggered: {
                            deletion.profileId = row.modelData.id;
                            deletion.message = qsTr("Remove \"%1\" from the profile library? Existing jobs and measurements keep their own copy.").arg(row.modelData.name);
                            deletion.open();
                        }
                    }
                }
            }
        }
    }
}
