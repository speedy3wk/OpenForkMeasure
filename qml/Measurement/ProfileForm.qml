pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../Design" as Design

ColumnLayout {
    id: form
    property var profiles: []
    property var metrics: []
    property var choices: []
    property bool customOnly: false
    property string objectNamePrefix: ""
    property int extraRevision: 0
    property var leqRule: null
    property var peakRule: null
    readonly property var availableMetrics: metrics.filter(function(metric) {
        return metric.customRule === true && metric.recordingAvailable === true;
    })
    readonly property real comparisonTextWidth: Math.max(atOrBelowMetrics.width, belowMetrics.width)
    readonly property var selectedProfile: selector.currentIndex >= 0 && selector.currentIndex < choices.length ? choices[selector.currentIndex] : null
    readonly property string profileId: selectedProfile ? selectedProfile.id : ""
    readonly property bool custom: customOnly || !!selectedProfile && (selectedProfile.id === "custom" || selectedProfile.saved === true)
    readonly property string rationale: custom ? reason.text : ""
    readonly property var rules: {
        form.extraRevision;
        if (!custom)
            return [];
        const result = [];
        for (let i = 0; i < additionalRules.count; ++i) {
            const entry = additionalRules.get(i);
            result.push(Object.assign({}, entry.definition, {
                limitDb: Number(entry.thresholdText), comparison: entry.comparison
            }));
        }
        if (leq.text.length)
            result.push(Object.assign({}, leqRule || {id: uniqueId("custom-leq-a", result), metric: "leqADb"},
                {limitDb: Number(leq.text), comparison: leqComparison.currentIndex === 1 ? "less-than" : "less-or-equal"}));
        if (peak.text.length)
            result.push(Object.assign({}, peakRule || {id: uniqueId("custom-peak-c", result), metric: "sampledPeakCDb"},
                {limitDb: Number(peak.text), comparison: peakComparison.currentIndex === 1 ? "less-than" : "less-or-equal"}));
        return result;
    }
    readonly property bool valid: !!selectedProfile && (!custom ||
        ((!leq.text.length || (leq.acceptableInput && finiteNumber(leq.text))) &&
         (!peak.text.length || (peak.acceptableInput && finiteNumber(peak.text))) &&
         extraInputsValid() &&
         (rules.length ? reason.text.trim().length > 0 : reason.text.trim().length === 0)))

    ListModel {
        id: additionalRules
        dynamicRoles: true
        onDataChanged: form.extraRevision++
        onCountChanged: form.extraRevision++
    }
    TextMetrics { id: atOrBelowMetrics; font: selector.font; text: qsTr("At or below") }
    TextMetrics { id: belowMetrics; font: selector.font; text: qsTr("Below") }
    function uniqueId(base, existing) {
        let id = base;
        let suffix = 2;
        while (existing.some(function(rule) { return rule.id === id; }))
            id = base + "-" + suffix++;
        return id;
    }
    function finiteNumber(text) {
        const value = text.trim();
        return /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/.test(value) &&
            Number.isFinite(Number(value));
    }
    function extraInputsValid() {
        form.extraRevision;
        for (let i = 0; i < additionalRules.count; ++i) {
            const entry = additionalRules.get(i);
            if (!finiteNumber(entry.thresholdText))
                return false;
        }
        return true;
    }
    function metricFor(id) {
        return metrics.find(function(metric) { return metric.id === id; }) || null;
    }
    function addRule() {
        if (additionalMetric.currentIndex < 0 || additionalMetric.currentIndex >= availableMetrics.length)
            return;
        const metric = availableMetrics[additionalMetric.currentIndex];
        const definition = {id: uniqueId("custom-" + metric.id, rules), metric: metric.id,
                            comparison: "less-or-equal"};
        additionalRules.append({definition: definition, thresholdText: "", comparison: definition.comparison});
    }
    function loadRules(profile) {
        leq.text = "";
        peak.text = "";
        leqRule = null;
        peakRule = null;
        leqComparison.currentIndex = 0;
        peakComparison.currentIndex = 0;
        additionalRules.clear();
        const rules = profile ? profile.assessmentRules || [] : [];
        reason.text = profile && rules.length ? profile.source : "";
        for (const rule of rules) {
            if (rule.metric === "leqADb" && !leqRule) {
                leqRule = rule;
                leq.text = String(rule.limitDb);
                leqComparison.currentIndex = rule.comparison === "less-than" ? 1 : 0;
            } else if (rule.metric === "sampledPeakCDb" && !peakRule) {
                peakRule = rule;
                peak.text = String(rule.limitDb);
                peakComparison.currentIndex = rule.comparison === "less-than" ? 1 : 0;
            } else {
                additionalRules.append({definition: rule, thresholdText: String(rule.limitDb),
                                        comparison: rule.comparison});
            }
        }
    }
    function openFor(profile) {
        choices = profiles.slice();
        const id = profile ? profile.templateId || profile.id : "";
        const index = choices.findIndex(function(p) { return p.id === id; });
        const customIndex = choices.findIndex(function(p) { return p.id === "custom"; });
        selector.currentIndex = index >= 0 ? index : customIndex >= 0 ? customIndex : 0;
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
        GridLayout {
            Layout.fillWidth: true
            columns: width >= leqComparison.implicitWidth + 120 + columnSpacing ? 2 : 1
            Design.ComboBox {
                id: leqComparison
                objectName: form.objectNamePrefix + "customLeqAComparison"
                model: [qsTr("At or below"), qsTr("Below")]
                implicitWidth: Math.max(140, form.comparisonTextWidth + leftPadding + rightPadding +
                                        (indicator ? indicator.width : 0) + 10)
                Layout.fillWidth: parent.columns === 1
                Accessible.name: qsTr("Leq threshold comparison")
            }
            Design.TextField {
                id: leq
                objectName: form.objectNamePrefix + "customLeqAThreshold"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                placeholderText: qsTr("No limit")
                Accessible.name: qsTr("Maximum Leq dB(A)")
                validator: DoubleValidator { locale: "C"; notation: DoubleValidator.ScientificNotation }
                inputMethodHints: Qt.ImhFormattedNumbersOnly
            }
        }
        Repeater {
            model: additionalRules
            delegate: ColumnLayout {
                id: extra
                required property int index
                required property var definition
                required property string thresholdText
                required property string comparison
                readonly property var descriptor: form.metricFor(definition.metric)
                Layout.fillWidth: true
                spacing: 4
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: extra.descriptor ? extra.descriptor.label + " · " + extra.descriptor.unit +
                        (extra.descriptor.recordingAvailable ? "" : qsTr(" · unavailable")) :
                        extra.definition.metric + qsTr(" · unavailable")
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: width >= extraComparison.implicitWidth + extraRemove.implicitWidth + 100 +
                             2 * columnSpacing ? 3 : 1
                    Design.ComboBox {
                        id: extraComparison
                        objectName: form.objectNamePrefix + "customComparison_" + extra.definition.id
                        model: [qsTr("At or below"), qsTr("Below")]
                        implicitWidth: Math.max(140, form.comparisonTextWidth + leftPadding + rightPadding +
                                                (indicator ? indicator.width : 0) + 10)
                        Layout.fillWidth: parent.columns === 1
                        currentIndex: extra.comparison === "less-than" ? 1 : 0
                        Accessible.name: qsTr("Threshold comparison")
                        onActivated: function(index) {
                            additionalRules.setProperty(extra.index, "comparison", index === 1 ? "less-than" : "less-or-equal");
                        }
                    }
                    Design.TextField {
                        objectName: form.objectNamePrefix + "customExtraThreshold_" + extra.definition.id
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: extra.thresholdText
                        placeholderText: qsTr("Limit")
                        Accessible.name: extra.descriptor ? qsTr("%1 limit").arg(extra.descriptor.label) : qsTr("Limit")
                        validator: DoubleValidator { locale: "C"; notation: DoubleValidator.ScientificNotation }
                        inputMethodHints: Qt.ImhFormattedNumbersOnly
                        onTextChanged: if (text !== extra.thresholdText)
                            additionalRules.setProperty(extra.index, "thresholdText", text)
                    }
                    Design.ToolButton {
                        id: extraRemove
                        text: qsTr("Remove")
                        Accessible.name: extra.descriptor ? qsTr("Remove %1 limit").arg(extra.descriptor.label) : qsTr("Remove limit")
                        onClicked: additionalRules.remove(extra.index)
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Design.ComboBox {
                id: additionalMetric
                objectName: form.objectNamePrefix + "additionalThresholdMetric"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                model: form.availableMetrics
                textRole: "label"
                Accessible.name: qsTr("Additional threshold metric")
            }
            Design.Button {
                objectName: form.objectNamePrefix + "addMeasurementThreshold"
                text: qsTr("Add limit")
                enabled: additionalMetric.currentIndex >= 0 && additionalMetric.currentIndex < form.availableMetrics.length
                onClicked: form.addRule()
            }
        }
        Design.Label { text: qsTr("Maximum sampled peak dB(C)"); Layout.fillWidth: true; wrapMode: Text.WordWrap }
        GridLayout {
            Layout.fillWidth: true
            columns: width >= peakComparison.implicitWidth + 120 + columnSpacing ? 2 : 1
            Design.ComboBox {
                id: peakComparison
                objectName: form.objectNamePrefix + "customPeakCComparison"
                model: [qsTr("At or below"), qsTr("Below")]
                implicitWidth: Math.max(140, form.comparisonTextWidth + leftPadding + rightPadding +
                                        (indicator ? indicator.width : 0) + 10)
                Layout.fillWidth: parent.columns === 1
                Accessible.name: qsTr("Peak threshold comparison")
            }
            Design.TextField {
                id: peak
                objectName: form.objectNamePrefix + "customPeakCThreshold"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                placeholderText: qsTr("No limit")
                Accessible.name: qsTr("Maximum sampled peak dB(C)")
                validator: DoubleValidator { locale: "C"; notation: DoubleValidator.ScientificNotation }
                inputMethodHints: Qt.ImhFormattedNumbersOnly
            }
        }
        Design.Label { text: qsTr("Threshold rationale / source"); Layout.fillWidth: true; wrapMode: Text.WordWrap }
        Design.TextField {
            id: reason
            objectName: form.objectNamePrefix + "customThresholdRationale"
            Layout.fillWidth: true
            maximumLength: 1000
            Accessible.name: qsTr("Threshold rationale / source")
        }
    }
}
