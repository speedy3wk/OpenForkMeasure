pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../Design" as Design

ColumnLayout {
    id: form
    property var profiles: []
    property var choices: []
    property bool customOnly: false
    property string objectNamePrefix: ""
    property var preservedRules: []
    property var leqRule: null
    property var peakRule: null
    readonly property var selectedProfile: selector.currentIndex >= 0 && selector.currentIndex < choices.length ? choices[selector.currentIndex] : null
    readonly property string profileId: selectedProfile ? selectedProfile.id : ""
    readonly property bool custom: customOnly || !!selectedProfile && (selectedProfile.id === "custom" || selectedProfile.saved === true)
    readonly property string rationale: custom ? reason.text : ""
    readonly property var rules: {
        if (!custom)
            return [];
        const result = preservedRules.slice();
        if (leq.text.length)
            result.push(Object.assign({}, leqRule || {id: "custom-leq-a", metric: "leqADb", comparison: "less-or-equal"}, {limitDb: Number(leq.text)}));
        if (peak.text.length)
            result.push(Object.assign({}, peakRule || {id: "custom-peak-c", metric: "sampledPeakCDb", comparison: "less-or-equal"}, {limitDb: Number(peak.text)}));
        return result;
    }
    readonly property bool valid: !!selectedProfile && (!custom ||
        ((!leq.text.length || leq.acceptableInput) && (!peak.text.length || peak.acceptableInput) &&
         (rules.length ? reason.text.trim().length > 0 : reason.text.trim().length === 0)))

    function loadRules(profile) {
        leq.text = "";
        peak.text = "";
        leqRule = null;
        peakRule = null;
        const extra = [];
        const rules = profile ? profile.assessmentRules || [] : [];
        reason.text = profile && rules.length ? profile.source : "";
        for (const rule of rules) {
            if (rule.metric === "leqADb" && !leqRule) {
                leqRule = rule;
                leq.text = String(rule.limitDb);
            } else if (rule.metric === "sampledPeakCDb" && !peakRule) {
                peakRule = rule;
                peak.text = String(rule.limitDb);
            } else {
                extra.push(rule);
            }
        }
        preservedRules = extra;
    }
    function openFor(profile) {
        choices = profiles.slice();
        const id = profile ? profile.templateId || profile.id : "";
        const index = choices.findIndex(function(p) { return p.id === id; });
        selector.currentIndex = index >= 0 ? index : profile ? choices.findIndex(function(p) { return p.id === "custom"; }) : 0;
        loadRules(profile && (profile.id === "custom" || profile.saved) ? profile : null);
    }
    spacing: 10
    Design.Label { text: qsTr("Procedure & limits"); font.bold: true }
    Design.ComboBox {
        id: selector
        objectName: form.objectNamePrefix + "measurementJobProfile"
        Layout.fillWidth: true
        visible: !form.customOnly
        model: form.choices
        textRole: "name"
        Accessible.name: qsTr("Measurement profile")
        onActivated: form.loadRules(form.custom ? form.selectedProfile : null)
    }
    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        visible: !form.customOnly
        text: form.selectedProfile ? form.selectedProfile.scope : ""
        color: Design.Theme.secondary
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: form.custom
        spacing: 8
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: qsTr("Leave thresholds and rationale empty to record without limits. Set limits only with a documented source or rationale.")
        }
        Design.Label { text: qsTr("Maximum Leq dB(A)"); Layout.fillWidth: true; wrapMode: Text.WordWrap }
        Design.TextField {
            id: leq
            objectName: form.objectNamePrefix + "customLeqAThreshold"
            Layout.fillWidth: true
            placeholderText: qsTr("No limit")
            Accessible.name: qsTr("Maximum Leq dB(A)")
            validator: DoubleValidator { locale: "C"; bottom: -300; top: 300 }
            inputMethodHints: Qt.ImhFormattedNumbersOnly
        }
        Design.Label { text: qsTr("Maximum sampled peak dB(C)"); Layout.fillWidth: true; wrapMode: Text.WordWrap }
        Design.TextField {
            id: peak
            objectName: form.objectNamePrefix + "customPeakCThreshold"
            Layout.fillWidth: true
            placeholderText: qsTr("No limit")
            Accessible.name: qsTr("Maximum sampled peak dB(C)")
            validator: DoubleValidator { locale: "C"; bottom: -300; top: 300 }
            inputMethodHints: Qt.ImhFormattedNumbersOnly
        }
        Design.Label { text: qsTr("Threshold rationale / source"); Layout.fillWidth: true; wrapMode: Text.WordWrap }
        Design.TextField {
            id: reason
            objectName: form.objectNamePrefix + "customThresholdRationale"
            Layout.fillWidth: true
            maximumLength: 1000
            Accessible.name: qsTr("Threshold rationale / source")
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: form.preservedRules.length > 0
            text: qsTr("%1 additional saved rules are preserved unchanged.").arg(form.preservedRules.length)
            color: Design.Theme.secondary
        }
    }
}
