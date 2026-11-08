pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../Design" as Design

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
    readonly property bool inputProblem: Number(point.droppedFrames) > 0 || Number(point.invalidSamples) > 0 || Number(point.clippedSamples) > 0 || (point.finished === true && point.inputComplete !== true)
    readonly property bool profileShowsPeak: profileRules.some(function(rule) { return rule.metric === "lcpeakInterpolatedEstimateDb"; })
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
    function corrected(value, offset) {
        return typeof value === "number" && Number.isFinite(value) ? value + offset : value;
    }
    function reading(value) {
        if (value === "-inf")
            return "-inf";
        return typeof value === "number" && Number.isFinite(value) ? value.toFixed(1) : "--";
    }
    padding: compact ? 8 : 16
    ColumnLayout {
        width: parent.width
        spacing: 8
        Design.Label {
            Layout.fillWidth: true
            visible: panel.pointName.length > 0
            text: panel.pointName
            font.pixelSize: 16
            font.bold: true
            elide: Text.ElideRight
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
                        text: metric.modelData.label || metric.modelData.metric
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredHeight: panel.compact ? 50 : panel.focusMode ? 100 : 65
                        objectName: panel.profileRules.length ? "profileMetricValue" : "liveMetricValue"
                        text: panel.reading(panel.history && metric.modelData.observedDb !== undefined ? metric.modelData.observedDb :
                            metric.modelData.currentDb === undefined ? metric.modelData.observedDb : metric.modelData.currentDb)
                        font.pixelSize: panel.compact ? 36 : panel.focusMode ? 80 : 52
                        font.weight: Font.DemiBold
                        fontSizeMode: Text.Fit
                        minimumPixelSize: 24
                        opacity: panel.current ? 1 : 0.5
                        color: metric.modelData.status === "over-limit" ? Design.Theme.danger : metric.modelData.status === "warning" ? Design.Theme.warning : Design.Theme.foreground
                        Accessible.name: metric.modelData.label + ": " + text + " " + metric.modelData.unit
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        color: Design.Theme.secondary
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        text: (metric.modelData.unit || "dB") + " · " + (panel.displayProfile ? qsTr("display reference") :
                            panel.profileRules.length || panel.correctionADb !== 0 || panel.correctionCDb !== 0 ?
                                qsTr("corrected location") : metric.modelData.note || qsTr("microphone"))
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        visible: metric.modelData.status === "over-limit" || metric.modelData.status === "warning"
                        text: metric.modelData.status === "over-limit" ? panel.displayProfile ?
                            qsTr("Above display reference") : qsTr("Above profile limit") : qsTr("Profile warning")
                        color: metric.modelData.status === "over-limit" ? Design.Theme.danger : Design.Theme.warning
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        visible: !!metric.modelData.window || !!metric.modelData.reason
                        color: Design.Theme.secondary
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        text: {
                            const window = metric.modelData.window;
                            if (!window)
                                return metric.modelData.reason || "";
                            const seconds = window.currentObservedSeconds === undefined ? window.observedSeconds : window.currentObservedSeconds;
                            return qsTr("%1 s observed · %2").arg(Number(seconds || 0).toFixed(seconds < 10 ? 1 : 0)).arg(metric.modelData.reason || qsTr("partial window"));
                        }
                    }
                }
            }
        }
        Design.Label {
            objectName: "recordingInputHealth"
            Layout.fillWidth: true
            visible: panel.inputProblem
            text: qsTr("Check input: %1 dropped frames, %2 clipped, %3 invalid samples.%4").arg(panel.point.droppedFrames || 0).arg(panel.point.clippedSamples || 0).arg(panel.point.invalidSamples || 0).arg(panel.point.finished && !panel.point.inputComplete ? qsTr(" Recording incomplete.") : "")
            color: Design.Theme.danger
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.AlertMessage
        }
        Design.Label {
            Layout.fillWidth: true
            visible: panel.profileRules.length === 0 && panel.point.lcpeakThresholdExceeded === true
            text: qsTr("C-weighted peak estimate reached the 135 dB reference threshold.")
            color: Design.Theme.warning
            wrapMode: Text.WordWrap
        }
        Design.ToolButton {
            visible: !panel.compact
            text: panel.detailsVisible ? qsTr("Hide additional values") : qsTr("Additional values")
            onClicked: panel.detailsVisible = !panel.detailsVisible
        }
        ColumnLayout {
            visible: panel.detailsVisible && !panel.compact
            Layout.fillWidth: true
            Design.Label {
                objectName: "additionalMicrophoneValues"
                Layout.fillWidth: true
                text: qsTr("Microphone values · LAF %1 · LAS %2 · LC Fast %3 · LAFmax %4 · LZeq %5").arg(panel.reading(panel.point.fastADb)).arg(panel.reading(panel.point.slowADb)).arg(panel.reading(panel.point.fastCDb)).arg(panel.reading(panel.point.fastMaximumADb)).arg(panel.reading(panel.point.leqZDb))
                wrapMode: Text.WordWrap
            }
            Repeater {
                model: panel.profileRules
                delegate: Design.Label {
                    required property var modelData
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("%1 · limit %2 %3 · maximum %4 · correction %5 dB").arg(modelData.label).arg(modelData.limitDb).arg(modelData.unit).arg(panel.reading(modelData.observedDb)).arg(modelData.correctionDb)
                }
            }
        }
    }
}
