pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

Sheet {
    id: library
    objectName: "measurementProfileLibrary"
    property var workspaceBackend: null
    property var remoteHost: null
    property bool canChoose: false
    property string commandId: ""
    property string action: ""
    readonly property var profiles: workspaceBackend ? workspaceBackend.profiles : []
    readonly property var builtInProfiles: profiles.filter(function(profile) { return !profile.saved; })
    readonly property var savedProfiles: profiles.filter(function(profile) { return !!profile.saved; })
    readonly property bool editable: !!workspaceBackend && workspaceBackend.ready &&
        (!remoteHost || remoteHost.workspaceSnapshot.profileTemplatesAvailable === true)
    signal profileSelected(var profile)
    function command(operation, args) {
        action = operation;
        commandId = remoteHost.workspaceCommand(operation, args);
        if (!commandId)
            workspaceBackend.lastError = qsTr("Remote control is unavailable.");
    }
    function ruleSummary(profile) {
        const metrics = workspaceBackend ? workspaceBackend.metricCatalog || [] : [];
        const rules = profile.assessmentRules || [];
        if (!rules.length)
            return qsTr("No limits");
        return rules.map(function(rule) {
            const metric = metrics.find(function(entry) { return entry.id === rule.metric; });
            return qsTr("%1 %2 %3 %4").arg(rule.label || (metric ? metric.label : rule.metric))
                .arg(rule.comparison === "less-than" ? "<" : "\u2264").arg(rule.limitDb)
                .arg(rule.unit || (metric ? metric.unit : "dB"));
        }).join(" · ");
    }
    function caption(profile) {
        if (profile.saved)
            return ruleSummary(profile);
        if (profile.id === "custom")
            return qsTr("Your own limits, or record without limits");
        return profile.scope || "";
    }
    title: qsTr("Profiles")
    subtitle: qsTr("Built-in procedures are fixed. Custom profiles are reusable templates; changing them never alters existing jobs or measurements.")
    preferredWidth: 600
    scrollObjectName: "measurementProfileLibraryScroll"

    component ProfileRow: ColumnLayout {
        id: row
        required property var modelData
        required property int index
        Layout.fillWidth: true
        spacing: 0
        Design.Divider { visible: row.index > 0 }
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
                    text: library.caption(row.modelData)
                    color: Design.Theme.secondary
                    font.pixelSize: Design.Theme.fontSizeBody
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
            }
            Design.Button {
                objectName: "useMeasurementProfile_" + row.modelData.id
                text: qsTr("Use")
                visible: library.canChoose
                enabled: !!library.workspaceBackend && library.workspaceBackend.ready && !library.commandId
                onClicked: { library.profileSelected(row.modelData); library.close(); }
            }
            Item {
                visible: !more.visible
                implicitWidth: more.implicitWidth
            }
            Design.ToolButton {
                id: more
                text: "⋯"
                font.pixelSize: Design.Theme.fontSizeTitle
                visible: !!row.modelData.saved || row.modelData.id === "custom"
                enabled: library.editable && !library.commandId
                Accessible.name: qsTr("Actions for %1").arg(row.modelData.name)
                onClicked: rowMenu.open()
                Design.Menu {
                    id: rowMenu
                    y: more.height
                    Design.MenuItem {
                        text: qsTr("Edit…")
                        visible: !!row.modelData.saved
                        height: visible ? implicitHeight : 0
                        onTriggered: editor.openFor(row.modelData, false)
                    }
                    Design.MenuItem {
                        text: qsTr("Duplicate…")
                        onTriggered: editor.openFor(row.modelData, true)
                    }
                    Design.MenuItem {
                        text: qsTr("Delete…")
                        visible: !!row.modelData.saved
                        height: visible ? implicitHeight : 0
                        onTriggered: {
                            deletion.profileId = row.modelData.id;
                            deletion.message = qsTr("Remove \"%1\" from the profile library? Existing jobs and measurements keep their own copy.")
                                .arg(row.modelData.name);
                            deletion.open();
                        }
                    }
                }
            }
        }
    }

    Design.SectionHeader { text: qsTr("Built-in") }
    Design.Card {
        Repeater {
            model: library.builtInProfiles
            delegate: ProfileRow {}
        }
    }
    Design.SectionHeader {
        Layout.topMargin: 6
        text: qsTr("Custom")
        Design.ToolButton {
            objectName: "newSavedMeasurementProfile"
            text: qsTr("New Profile…")
            enabled: library.editable && !library.commandId
            onClicked: editor.openFor(null, false)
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
            delegate: ProfileRow {}
        }
    }
    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        visible: !!library.workspaceBackend && library.workspaceBackend.lastError.length > 0
        text: library.workspaceBackend ? library.workspaceBackend.lastError : ""
        color: Design.Theme.danger
    }
    actions: [
        Design.Button { text: qsTr("Done"); highlighted: true; onClicked: library.close() }
    ]

    Sheet {
        id: editor
        objectName: "savedMeasurementProfileEditor"
        property string profileId: ""
        function openFor(profile, duplicate) {
            profileId = profile && profile.saved && !duplicate ? profile.id : "";
            name.text = profile && profile.saved ? profile.name + (duplicate ? qsTr(" copy") : "") : "";
            form.openFor(profile);
            open();
            scrollToTop();
            name.forceActiveFocus();
        }
        title: profileId ? qsTr("Edit Profile") : qsTr("New Profile")
        preferredWidth: 560
        scrollObjectName: "savedMeasurementProfileScroll"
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
        actions: [
            Design.Button { text: qsTr("Cancel"); onClicked: editor.close() },
            Design.Button {
                objectName: "saveMeasurementProfileTemplate"
                text: qsTr("Save")
                highlighted: true
                enabled: form.valid && name.text.trim().length > 0 && !library.commandId && library.editable
                onClicked: {
                    if (library.remoteHost)
                        library.command("saveProfile", {name: name.text, assessmentRules: form.rules,
                            rationale: form.rationale, profileId: editor.profileId});
                    else if (library.workspaceBackend.saveProfile(name.text, form.rules, form.rationale, editor.profileId))
                        editor.close();
                }
            }
        ]
    }
    ConfirmationDialog {
        id: deletion
        property string profileId: ""
        title: qsTr("Delete Profile?")
        confirmText: qsTr("Delete")
        destructive: true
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
        editor.close();
        deletion.close();
        close();
    }
}
