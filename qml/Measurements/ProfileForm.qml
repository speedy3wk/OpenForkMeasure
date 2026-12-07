pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure

ColumnLayout {
    id: form

    property list<profile> profiles: []
    property list<metricCatalogEntry> metrics: []
    property list<profile> choices: []
    property bool customOnly: false
    property string objectNamePrefix: ""
    property int extraRevision: 0
    property var leqRule: null
    property var peakRule: null
    readonly property list<metricCatalogEntry> availableMetrics: metrics.filter(function (metric: metricCatalogEntry): bool {
        return metric.customRule === true && metric.recordingAvailable === true;
    })
    readonly property real comparisonTextWidth: Math.max(atOrBelowMetrics.width, belowMetrics.width)
    readonly property list<string> comparisonChoices: [qsTr("At or below"), qsTr("Below")]
    readonly property profile selectedProfile: selector.currentIndex >= 0 && selector.currentIndex < choices.length ? choices[selector.currentIndex] : ({})
    readonly property string profileId: selectedProfile.id
    readonly property bool custom: customOnly || (selectedProfile.id === "custom" || selectedProfile.saved === true)
    readonly property string rationale: custom ? reason.text : ""
    // The revision makes edits to ListModel roles invalidate these derived values.
    readonly property var rules: buildRules(form.extraRevision)
    readonly property bool valid: selectedProfile.id.length > 0 && (!custom || ((!leqRow.threshold.text.length || (leqRow.threshold.acceptableInput && finiteNumber(leqRow.threshold.text))) && (!peakRow.threshold.text.length || (peakRow.threshold.acceptableInput && finiteNumber(peakRow.threshold.text))) && extraInputsValid(form.extraRevision) && (rules.length ? reason.text.trim().length > 0 : reason.text.trim().length === 0)))

    function buildRules(revision: var): var {
        if (!custom)
            return [];
        const result = [];
        for (let i = 0; i < additionalRules.count; ++i) {
            const entry = additionalRules.get(i);
            const rule = {
                id: entry.definition.id,
                metric: entry.definition.metric,
                limitDb: Number(entry.thresholdText),
                comparison: entry.comparison
            };
            if (entry.definition.windowMinutes > 0)
                rule.windowMinutes = entry.definition.windowMinutes;
            result.push(rule);
        }
        if (leqRow.threshold.text.length) {
            result.push({
                id: leqRule ? leqRule.id : uniqueId("custom-leq-a", result),
                metric: "leqADb",
                limitDb: Number(leqRow.threshold.text),
                comparison: leqRow.comparison.currentIndex === 1 ? "less-than" : "less-or-equal"
            });
        }
        if (peakRow.threshold.text.length) {
            result.push({
                id: peakRule ? peakRule.id : uniqueId("custom-peak-c", result),
                metric: "sampledPeakCDb",
                limitDb: Number(peakRow.threshold.text),
                comparison: peakRow.comparison.currentIndex === 1 ? "less-than" : "less-or-equal"
            });
        }
        return result;
    }

    function uniqueId(base: string, existing: var): string {
        let id = base;
        let suffix = 2;
        while (existing.some(function (rule: var): bool {
            return rule.id === id;
        }))
            id = base + "-" + suffix++;
        return id;
    }

    function finiteNumber(text: string): bool {
        const value = text.trim();
        return /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/.test(value) && Number.isFinite(Number(value));
    }

    function extraInputsValid(revision: var): bool {
        for (let i = 0; i < additionalRules.count; ++i) {
            const entry = additionalRules.get(i);
            if (!finiteNumber(entry.thresholdText))
                return false;
        }
        return true;
    }

    function metricIndex(id: string): int {
        return form.metrics.findIndex(function (metric: metricCatalogEntry): bool {
            return metric.id === id;
        });
    }

    function addRule() {
        if (additionalMetric.currentIndex < 0 || additionalMetric.currentIndex >= availableMetrics.length)
            return;
        const metric = availableMetrics[additionalMetric.currentIndex];
        const definition = {
            id: uniqueId("custom-" + metric.id, rules),
            metric: metric.id,
            comparison: "less-or-equal"
        };
        if (metric.windowConfiguration === "windowMinutes")
            definition.windowMinutes = 1;
        additionalRules.append({
            definition: definition,
            thresholdText: "",
            comparison: definition.comparison
        });
    }

    function setWindowMinutes(index: int, minutes: int): void {
        const def = additionalRules.get(index).definition;
        additionalRules.setProperty(index, "definition", {
            id: def.id,
            metric: def.metric,
            comparison: def.comparison,
            windowMinutes: minutes
        });
    }

    function loadRules(profile: var): void {
        leqRow.threshold.text = "";
        peakRow.threshold.text = "";
        leqRule = null;
        peakRule = null;
        leqRow.comparison.currentIndex = 0;
        peakRow.comparison.currentIndex = 0;
        additionalRules.clear();
        const rules = profile ? profile.assessmentRules || [] : [];
        reason.text = profile && rules.length ? profile.source : "";
        for (const rule of rules) {
            if (rule.metric === "leqADb" && !leqRule) {
                leqRule = rule;
                leqRow.threshold.text = String(rule.limitDb);
                leqRow.comparison.currentIndex = rule.comparison === "less-than" ? 1 : 0;
            } else if (rule.metric === "sampledPeakCDb" && !peakRule) {
                peakRule = rule;
                peakRow.threshold.text = String(rule.limitDb);
                peakRow.comparison.currentIndex = rule.comparison === "less-than" ? 1 : 0;
            } else {
                additionalRules.append({
                    definition: rule,
                    thresholdText: String(rule.limitDb),
                    comparison: rule.comparison
                });
            }
        }
    }

    function openFor(profile: var): void {
        const list = [];
        for (let i = 0; i < profiles.length; ++i)
            list.push(profiles[i]);
        choices = list;
        const id = profile ? profile.templateId || profile.id : "";
        const index = choices.findIndex(function (p: profile): bool {
            return p.id === id;
        });
        const customIndex = choices.findIndex(function (p: profile): bool {
            return p.id === "custom";
        });
        selector.currentIndex = index >= 0 ? index : customIndex >= 0 ? customIndex : 0;
        loadRules(profile && (profile.id === "custom" || profile.saved) ? profile : null);
    }

    spacing: 8

    ListModel {
        id: additionalRules

        dynamicRoles: true

        onDataChanged: form.extraRevision++
        onCountChanged: form.extraRevision++
    }

    TextMetrics {
        id: atOrBelowMetrics

        font: additionalMetric.font
        text: qsTr("At or below")
    }

    TextMetrics {
        id: belowMetrics

        font: additionalMetric.font
        text: qsTr("Below")
    }

    Design.SectionHeader {
        visible: !form.customOnly
        text: qsTr("Profile")
    }

    ProfileCaption {
        id: captions

        metrics: form.metrics
    }

    // A list of profiles instead of a drop-down; each row carries its scope or limits.
    Design.Card {
        id: selector

        property int currentIndex: -1
        readonly property string currentText: currentIndex >= 0 && currentIndex < form.choices.length ? form.choices[currentIndex].name : ""

        signal activated(int index)

        objectName: form.objectNamePrefix + "measurementJobProfile"
        visible: !form.customOnly

        onActivated: function (index: int): void {
            form.loadRules(form.custom ? form.selectedProfile : null);
        }

        Repeater {
            model: form.choices

            delegate: ColumnLayout {
                id: choice

                required property profile modelData
                required property int index
                readonly property bool selected: selector.currentIndex === choice.index

                Layout.fillWidth: true
                spacing: 0

                Design.Divider {
                    visible: choice.index > 0
                }

                ItemDelegate {
                    id: choiceRow

                    objectName: form.objectNamePrefix + "profileChoice_" + choice.modelData.id
                    Layout.fillWidth: true
                    Layout.topMargin: 2
                    Layout.bottomMargin: 2
                    hoverEnabled: true
                    topPadding: 8
                    bottomPadding: 8
                    leftPadding: 8
                    rightPadding: 8
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: choice.modelData.name
                    Accessible.description: captions.caption(choice.modelData)
                    Accessible.checked: choice.selected

                    contentItem: RowLayout {
                        spacing: 10

                        Rectangle {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 2
                            implicitWidth: 16
                            implicitHeight: 16
                            radius: Design.Theme.radius
                            color: "transparent"
                            border.width: 1
                            border.color: choice.selected ? Design.Theme.accent : Design.Theme.border

                            Rectangle {
                                anchors.centerIn: parent
                                width: 8
                                height: 8
                                radius: Design.Theme.radiusSmall
                                visible: choice.selected
                                color: Design.Theme.accent
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Design.Label {
                                Layout.fillWidth: true
                                text: choice.modelData.name
                                font.weight: choice.selected ? Font.DemiBold : Font.Normal
                                wrapMode: Text.WordWrap
                            }

                            Design.Label {
                                Layout.fillWidth: true
                                visible: text.length > 0
                                text: captions.caption(choice.modelData)
                                color: Design.Theme.secondary
                                font.pointSize: Design.Theme.fontSizeBody
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                    background: Rectangle {
                        radius: Design.Theme.radiusMedium
                        color: choice.selected ? Design.Theme.selection : choiceRow.hovered ? Design.Theme.hover : "transparent"
                        border.color: choiceRow.activeFocus ? Design.Theme.accent : "transparent"
                    }

                    onClicked: {
                        selector.currentIndex = choice.index;
                        selector.activated(choice.index);
                    }
                }
            }
        }
    }

    Design.SectionHeader {
        Layout.topMargin: form.customOnly ? 0 : 6
        visible: form.custom
        text: qsTr("Limits")
    }

    Design.Card {
        visible: form.custom

        LimitRow {
            id: leqRow

            label: qsTr("Leq · dB(A)")
            comparison.objectName: form.objectNamePrefix + "customLeqAComparison"
            comparison.Accessible.name: qsTr("Leq threshold comparison")
            threshold.objectName: form.objectNamePrefix + "customLeqAThreshold"
            threshold.Accessible.name: qsTr("Maximum Leq dB(A)")
        }

        Design.Divider {
        }

        LimitRow {
            id: peakRow

            label: qsTr("Sampled peak · dB(C)")
            comparison.objectName: form.objectNamePrefix + "customPeakCComparison"
            comparison.Accessible.name: qsTr("Peak threshold comparison")
            threshold.objectName: form.objectNamePrefix + "customPeakCThreshold"
            threshold.Accessible.name: qsTr("Maximum sampled peak dB(C)")
        }

        Repeater {
            model: additionalRules

            delegate: ColumnLayout {
                id: extra

                required property int index
                required property var definition
                required property string thresholdText
                required property string comparison
                readonly property int metricIndex: form.metricIndex(extra.definition.metric)
                readonly property bool hasDescriptor: extra.metricIndex >= 0

                Layout.fillWidth: true
                spacing: 0

                Design.Divider {
                }

                LimitRow {
                    removable: true
                    label: {
                        if (!extra.hasDescriptor)
                            return qsTr("%1 · unavailable").arg(extra.definition.metric);
                        const descriptor = form.metrics[extra.metricIndex];
                        return descriptor.recordingAvailable ? qsTr("%1 · %2").arg(descriptor.label, descriptor.unit) : qsTr("%1 · %2 · unavailable").arg(descriptor.label, descriptor.unit);
                    }
                    comparison.objectName: form.objectNamePrefix + "customComparison_" + extra.definition.id
                    comparison.currentIndex: extra.comparison === "less-than" ? 1 : 0
                    comparison.Accessible.name: qsTr("Threshold comparison")
                    threshold.objectName: form.objectNamePrefix + "customExtraThreshold_" + extra.definition.id
                    threshold.text: extra.thresholdText
                    threshold.placeholderText: qsTr("Limit")
                    threshold.Accessible.name: extra.hasDescriptor ? qsTr("%1 limit").arg(form.metrics[extra.metricIndex].label) : qsTr("Limit")
                    remove.Accessible.name: extra.hasDescriptor ? qsTr("Remove %1 limit").arg(form.metrics[extra.metricIndex].label) : qsTr("Remove limit")

                    onComparisonActivated: function (index) {
                        additionalRules.setProperty(extra.index, "comparison", index === 1 ? "less-than" : "less-or-equal");
                    }
                    onThresholdEdited: function (text) {
                        if (text !== extra.thresholdText)
                            additionalRules.setProperty(extra.index, "thresholdText", text);
                    }
                    onRemoveRequested: additionalRules.remove(extra.index)
                }

                RowLayout {
                    id: windowRow

                    readonly property list<int> options: extra.hasDescriptor ? form.metrics[extra.metricIndex].windowOptionsMinutes : []

                    visible: options.length > 0
                    Layout.fillWidth: true
                    Layout.bottomMargin: 6
                    spacing: 8

                    Design.Label {
                        Layout.fillWidth: true
                        color: Design.Theme.secondary
                        font.pointSize: Design.Theme.fontSizeBody
                        text: qsTr("Sliding window")
                    }

                    Design.ComboBox {
                        objectName: form.objectNamePrefix + "customWindow_" + extra.definition.id
                        implicitWidth: 150
                        model: windowRow.options.map(function (minutes: int): string {
                            return minutes === 1 ? qsTr("1 minute") : qsTr("%1 minutes").arg(minutes);
                        })
                        currentIndex: windowRow.options.indexOf(extra.definition.windowMinutes || 0)
                        Accessible.name: qsTr("%1 window").arg(extra.hasDescriptor ? form.metrics[extra.metricIndex].label : "")

                        onActivated: function (index: int) {
                            form.setWindowMinutes(extra.index, windowRow.options[index]);
                        }
                    }
                }
            }
        }

        Design.Divider {
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            Layout.bottomMargin: 6
            spacing: 8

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
                text: qsTr("Add Limit")
                enabled: additionalMetric.currentIndex >= 0 && additionalMetric.currentIndex < form.availableMetrics.length

                onClicked: form.addRule()
            }
        }
    }

    Design.Label {
        Layout.fillWidth: true
        visible: form.custom
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        font.pointSize: Design.Theme.fontSizeBody
        text: qsTr("Leave all limits empty to record without limits.")
    }

    Design.SectionHeader {
        Layout.topMargin: 6
        visible: form.custom
        text: qsTr("Source of the limits")
    }

    Design.TextField {
        id: reason

        objectName: form.objectNamePrefix + "customThresholdRationale"
        Layout.fillWidth: true
        visible: form.custom
        maximumLength: 1000
        placeholderText: form.rules.length ? qsTr("Required: standard, permit or agreement") : qsTr("Only needed when limits are set")
        Accessible.name: qsTr("Threshold rationale / source")
    }

    component LimitRow: GridLayout {
        id: limit

        property string label: ""
        property bool removable: false
        property alias comparison: comparisonBox
        property alias threshold: thresholdField
        property alias remove: removeButton
        readonly property real controlsWidth: comparisonBox.implicitWidth + 96 + columnSpacing + (removable ? removeButton.implicitWidth + columnSpacing : 0)
        readonly property bool inline: width >= labelText.implicitWidth + columnSpacing + controlsWidth
        readonly property bool stacked: !inline && width < controlsWidth

        signal comparisonActivated(int index)
        signal thresholdEdited(string text)
        signal removeRequested

        Layout.fillWidth: true
        Layout.topMargin: 6
        Layout.bottomMargin: 6
        columns: stacked ? 1 : removable ? (inline ? 4 : 3) : (inline ? 3 : 2)
        columnSpacing: 8
        rowSpacing: 6

        Design.Label {
            id: labelText

            Layout.fillWidth: true
            Layout.columnSpan: limit.inline ? 1 : limit.columns
            text: limit.label
            wrapMode: Text.WordWrap
        }

        Design.ComboBox {
            id: comparisonBox

            model: form.comparisonChoices
            implicitWidth: Math.max(140, form.comparisonTextWidth + leftPadding + rightPadding + (indicator ? indicator.width : 0) + 10)
            Layout.fillWidth: limit.stacked

            onActivated: function (index) {
                limit.comparisonActivated(index);
            }
        }

        Design.TextField {
            id: thresholdField

            Layout.preferredWidth: limit.stacked ? -1 : 96
            Layout.fillWidth: limit.stacked || !limit.inline
            Layout.minimumWidth: 0
            horizontalAlignment: TextInput.AlignRight
            font.features: Design.Theme.tabularFigures
            placeholderText: qsTr("No limit")
            inputMethodHints: Qt.ImhFormattedNumbersOnly

            validator: DoubleValidator {
                locale: "C"
                notation: DoubleValidator.ScientificNotation
            }

            onTextChanged: limit.thresholdEdited(text)
        }

        Design.ToolButton {
            id: removeButton

            visible: limit.removable
            text: "\u2212"
            Accessible.name: qsTr("Remove limit")

            onClicked: limit.removeRequested()
        }
    }
}
