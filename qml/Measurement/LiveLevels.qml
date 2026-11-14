pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

Design.Frame {
    id: panel
    required property var point
    required property string pointName
    property bool current: false
    property bool compact: false
    property bool focusMode: false
    property bool history: false
    property bool displayProfile: false
    property real correctionADb: 0
    property real correctionCDb: 0
    property int windowMinutes: 1
    property var profileRules: []
    property bool detailsVisible: false
    readonly property bool clipped: point.observation !== true && Number(point.clippedSamples) > 0
    readonly property bool lostInput: Number(point.droppedFrames) > 0 || Number(point.invalidSamples) > 0
    readonly property bool incomplete: point.finished === true && point.inputComplete !== true
    readonly property bool inputProblem: clipped || lostInput || incomplete
    readonly property string inputText: {
        const sentences = [];
        if (clipped)
            sentences.push(qsTr("The input clipped. Values marked ≥ are lower bounds. Reduce the input gain and re-calibrate before the next measurement."));
        if (lostInput)
            sentences.push(qsTr("Some audio was lost or invalid, so affected levels are unavailable."));
        if (incomplete)
            sentences.push(qsTr("The recording is incomplete."));
        return sentences.join(" ");
    }
    readonly property var primaryMetrics: {
        if (profileRules.length)
            return profileRules.slice(0, 3);
        if (point.observation === true)
            return [{label: qsTr("LAeq 1 min"), unit: "dB(A)", currentDb: corrected(point.shortLeqADb, correctionADb), note: qsTr("rolling")},
                {label: "LAF", unit: "dB(A)", currentDb: corrected(point.fastADb, correctionADb), note: qsTr("Fast")},
                {label: "LAS", unit: "dB(A)", currentDb: corrected(point.slowADb, correctionADb), note: qsTr("Slow")}];
        if (history)
            return [{label: qsTr("LAeq"), unit: "dB(A)", currentDb: corrected(point.leqADb, correctionADb), note: qsTr("whole recording")},
                {label: qsTr("LCeq"), unit: "dB(C)", currentDb: corrected(point.leqCDb, correctionCDb), note: qsTr("whole recording")},
                {label: qsTr("LC peak estimate"), unit: "dB(C)", currentDb: corrected(point.lcpeakInterpolatedEstimateDb, correctionCDb), note: qsTr("recorded maximum")}];
        return [{label: qsTr("LAeq"), unit: "dB(A)", currentDb: corrected(point.leqADb, correctionADb), note: qsTr("since start")},
            {label: qsTr("LAeq %1 min").arg(point.shortLeqWindowMinutes || windowMinutes), unit: "dB(A)", currentDb: corrected(point.shortLeqADb, correctionADb), note: qsTr("rolling")},
            {label: qsTr("LC peak estimate"), unit: "dB(C)", currentDb: corrected(point.lcpeakInterpolatedEstimateDb, correctionCDb), note: qsTr("interpolated, since start")}];
    }
    readonly property var triggeredRules: profileRules.filter(function(rule: var): bool {
        return rule.status === "over-limit" || rule.status === "warning";
    })
    readonly property bool profileOverLimit: triggeredRules.some(function(rule: var): bool { return rule.status === "over-limit"; })
    function corrected(value: var, offset: real): var {
        return typeof value === "number" && Number.isFinite(value) ? value + offset : value;
    }
    function reading(value: var, lowerBound: bool): string {
        if (value === "-inf")
            return "-inf";
        if (typeof value !== "number" || !Number.isFinite(value))
            return "--";
        return (lowerBound ? "≥ " : "") + value.toFixed(1);
    }
    function clock(seconds: real): string {
        const whole = Math.max(0, Math.floor(seconds));
        return Math.floor(whole / 60) + ":" + String(whole % 60).padStart(2, "0");
    }
    function metricValue(metric: var): var {
        if (panel.history && metric.observedDb !== undefined && metric.observedDb !== null)
            return metric.observedDb;
        return metric.currentDb === undefined ? metric.observedDb : metric.currentDb;
    }
    function windowText(metric: var): string {
        const window = metric.window;
        if (!window)
            return metric.lowerBound ? qsTr("Lower bound because the input clipped.") : metric.reason || "";
        if (window.complete === true && window.valid === true)
            return metric.lowerBound ? qsTr("Lower bound because the input clipped.") : "";
        if (window.valid !== true)
            return qsTr("Unavailable because timing or input was uncertain.");
        const seconds = window.currentObservedSeconds === undefined ? window.observedSeconds : window.currentObservedSeconds;
        const text = qsTr("Provisional · %1 of 30:00").arg(clock(seconds || 0));
        return metric.lowerBound ? text + " · " + qsTr("lower bound") : text;
    }
    padding: compact ? 8 : 16
    ColumnLayout {
        width: parent.width
        spacing: 8
        Design.Label {
            Layout.fillWidth: true
            visible: panel.pointName.length > 0
            text: panel.pointName
            font.pixelSize: Design.Theme.fontSizeLarge
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        Design.Label {
            objectName: "profileAssessmentAlert"
            Layout.fillWidth: true
            visible: panel.triggeredRules.length > 0
            wrapMode: Text.WordWrap
            color: panel.profileOverLimit ? Design.Theme.danger : Design.Theme.warning
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
            text: (panel.profileOverLimit ? panel.displayProfile ? qsTr("Above display reference: ") :
                qsTr("Above profile limit: ") : qsTr("Profile warning: ")) +
                panel.triggeredRules.map(function(rule: var): string {
                    return rule.label + ": " + panel.reading(panel.metricValue(rule), rule.lowerBound) +
                        " / " + Number(rule.limitDb).toFixed(1) + " " + rule.unit;
                }).join(" · ")
        }
        GridLayout {
            objectName: "primaryMeasurementMetrics"
            Layout.fillWidth: true
            columns: panel.availableWidth >= 480 ? 3 : 1
            uniformCellWidths: true
            columnSpacing: 16
            Repeater {
                model: panel.primaryMetrics.length
                delegate: ColumnLayout {
                    id: metric
                    required property int index
                    readonly property var modelData: panel.primaryMetrics[index] || ({})
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 4
                    Design.Label {
                        Layout.fillWidth: true
                        text: metric.modelData.label || qsTr("Level")
                        color: Design.Theme.secondary
                        font.pixelSize: Design.Theme.fontSizeBody
                        font.weight: Font.DemiBold
                        wrapMode: Text.WordWrap
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredHeight: panel.compact ? 50 : panel.focusMode ? 100 : 65
                        objectName: panel.profileRules.length ? "profileMetricValue" : "liveMetricValue"
                        text: panel.reading(panel.metricValue(metric.modelData), metric.modelData.lowerBound === true ||
                            panel.profileRules.length === 0 && panel.clipped)
                        font.pixelSize: panel.compact ? Design.Theme.fontSizeMeterCompact : panel.focusMode ? Design.Theme.fontSizeMeterFocus : Design.Theme.fontSizeMeter
                        font.weight: Font.DemiBold
                        font.features: Design.Theme.tabularFigures
                        fontSizeMode: Text.Fit
                        minimumPixelSize: 24
                        opacity: panel.current ? 1 : 0.5
                        color: metric.modelData.status === "over-limit" ? Design.Theme.danger : metric.modelData.status === "warning" ? Design.Theme.warning : Design.Theme.foreground
                        Accessible.name: metric.modelData.label + ": " + text + " " + metric.modelData.unit
                    }
                    Design.Label {
                        objectName: "profileMetricDetail"
                        Layout.fillWidth: true
                        color: Design.Theme.secondary
                        font.pixelSize: Design.Theme.fontSizeCaption
                        wrapMode: Text.WordWrap
                        text: (metric.modelData.unit || "dB") + " · " + (metric.modelData.occupational ?
                            qsTr("microphone position") : panel.displayProfile ? qsTr("display reference") :
                            panel.profileRules.length || panel.correctionADb !== 0 || panel.correctionCDb !== 0 ?
                                qsTr("at audience location") : metric.modelData.note || qsTr("microphone")) +
                            (typeof metric.modelData.dosePercent === "number" ?
                                " · " + (metric.modelData.lowerBound === true ? "≥ " : "") +
                                    qsTr("dose %1 %").arg(metric.modelData.dosePercent.toFixed(1)) : "")
                        Accessible.name: text
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        visible: metric.modelData.status === "over-limit" || metric.modelData.status === "warning"
                        text: metric.modelData.status === "over-limit" ? panel.displayProfile ?
                            qsTr("Above display reference") : qsTr("Above profile limit") : qsTr("Profile warning")
                        color: metric.modelData.status === "over-limit" ? Design.Theme.danger : Design.Theme.warning
                        font.pixelSize: Design.Theme.fontSizeCaption
                        wrapMode: Text.WordWrap
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        objectName: "metricWindowNote"
                        visible: text.length > 0
                        color: metric.modelData.lowerBound === true ? Design.Theme.warning : Design.Theme.secondary
                        font.pixelSize: Design.Theme.fontSizeCaption
                        wrapMode: Text.WordWrap
                        text: panel.windowText(metric.modelData)
                    }
                }
            }
        }
        Design.Label {
            objectName: "recordingInputHealth"
            Layout.fillWidth: true
            visible: panel.inputProblem
            text: panel.inputText
            color: panel.lostInput || panel.incomplete ? Design.Theme.danger : Design.Theme.warning
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.AlertMessage
        }
        Design.Disclosure {
            visible: !panel.compact
            text: qsTr("More values")
            checked: panel.detailsVisible
            onToggled: panel.detailsVisible = checked
        }
        ColumnLayout {
            visible: panel.detailsVisible && !panel.compact
            Layout.fillWidth: true
            spacing: 4
            Design.Label {
                objectName: "additionalMicrophoneValues"
                Layout.fillWidth: true
                text: qsTr("At the microphone · LAF %1 · LAS %2 · LC Fast %3 · LAFmax %4 · LZeq %5").arg(panel.reading(panel.point.fastADb, false)).arg(panel.reading(panel.point.slowADb, false)).arg(panel.reading(panel.point.fastCDb, false)).arg(panel.reading(panel.point.fastMaximumADb, false)).arg(panel.reading(panel.point.leqZDb, false))
                color: Design.Theme.secondary
                font.pixelSize: Design.Theme.fontSizeBody
                wrapMode: Text.WordWrap
            }
            Repeater {
                model: panel.profileRules
                delegate: Design.Label {
                    required property var modelData
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Design.Theme.secondary
                    font.pixelSize: Design.Theme.fontSizeBody
                    text: qsTr("%1 · maximum %2 · limit %3 %4 · correction %5 dB").arg(modelData.label).arg(panel.reading(modelData.observedDb, false)).arg(Number(modelData.limitDb).toFixed(1)).arg(modelData.unit).arg(modelData.correctionDb)
                }
            }
        }
    }
}
