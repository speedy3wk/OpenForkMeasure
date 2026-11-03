pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Frame {
    id: panel

    property bool current: false
    readonly property bool inputProblem: Number(point.droppedFrames) > 0 || Number(point.invalidSamples) > 0 || Number(point.clippedSamples) > 0 || (point.finished === true && point.inputComplete !== true)
    readonly property color outline: Material.theme === Material.Dark ? "#373A43" : "#E0E4EB"
    required property var point
    required property string pointName
    readonly property color surface: Material.theme === Material.Dark ? "#22242A" : "#F4F6FA"
    property int windowMinutes: 1
    property var profileRules: []
    readonly property bool profileShowsPeak: profileRules.some(function (rule) {
        return rule.metric === "lcpeakInterpolatedEstimateDb";
    })

    function reading(value) {
        if (value === "-inf")
            return "-inf";
        return typeof value === "number" && Number.isFinite(value) ? value.toFixed(1) : "--";
    }

    padding: 16

    background: Rectangle {
        border.color: panel.outline
        color: panel.Material.backgroundColor
        radius: 10
    }

    ColumnLayout {
        spacing: 12
        width: parent.width

        Label {
            Layout.fillWidth: true
            font.bold: true
            font.pixelSize: 20
            text: panel.pointName
            wrapMode: Text.WordWrap
        }
        GridLayout {
            Layout.fillWidth: true
            columns: panel.availableWidth >= 500 ? 2 : 1
            uniformCellWidths: true
            visible: panel.profileRules.length > 0
            Repeater {
                model: panel.profileRules
                delegate: Frame {
                    id: profileTile
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    padding: 14
                    background: Rectangle {
                        radius: 8
                        color: panel.surface
                        border.width: 2
                        border.color: profileTile.modelData.status === "over-limit" ? Material.color(Material.Red) : profileTile.modelData.status === "warning" ? Material.color(Material.Amber) : panel.outline
                    }
                    ColumnLayout {
                        width: parent.width
                        Label {
                            Layout.fillWidth: true
                            font.bold: true
                            text: profileTile.modelData.label
                            wrapMode: Text.WordWrap
                        }
                        Label {
                            Layout.fillWidth: true
                            font.pixelSize: 44
                            minimumPixelSize: 22
                            fontSizeMode: Text.Fit
                            objectName: "profileMetricValue"
                            text: panel.reading(profileTile.modelData.currentDb)
                            opacity: panel.current ? 1 : 0.55
                            color: profileTile.modelData.status === "over-limit" ? Material.color(Material.Red) : profileTile.modelData.status === "warning" ? Material.color(Material.Amber) : panel.Material.foreground
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Limit %1 %2 | maximum %3 | correction %4 dB").arg(profileTile.modelData.limitDb).arg(profileTile.modelData.unit).arg(panel.reading(profileTile.modelData.observedDb)).arg(profileTile.modelData.correctionDb)
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            visible: !!profileTile.modelData.reason
                            text: profileTile.modelData.reason || ""
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            visible: !!profileTile.modelData.window
                            text: {
                                const window = profileTile.modelData.window || {};
                                const start = window.currentStartUtc ? new Date(window.currentStartUtc).toLocaleTimeString(Qt.locale(), "hh:mm") : "";
                                const end = window.currentEndUtc ? new Date(window.currentEndUtc).toLocaleTimeString(Qt.locale(), "hh:mm") : "";
                                return (start && end ? start + " - " + end + " | " : "") + qsTr("%1 s observed; missing event time is not included.").arg(Number(window.currentObservedSeconds || window.observedSeconds || 0).toFixed(1));
                            }
                        }
                    }
                }
            }
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Levels at the microphone (before audience-location corrections)")
            visible: panel.profileRules.length > 0
            wrapMode: Text.WordWrap
        }
        Label {
            Accessible.role: Accessible.AlertMessage
            Layout.fillWidth: true
            color: Material.color(Material.Red)
            objectName: "recordingInputHealth"
            text: qsTr("Check input: %1 dropped frames, %2 clipped samples, %3 invalid samples.%4").arg(panel.point.droppedFrames).arg(panel.point.clippedSamples).arg(panel.point.invalidSamples).arg(panel.point.finished && !panel.point.inputComplete ? qsTr(" Recording is incomplete.") : "")
            visible: panel.inputProblem
            wrapMode: Text.WordWrap
        }
        GridLayout {
            Layout.fillWidth: true
            columnSpacing: 10
            columns: panel.availableWidth >= 720 ? 4 : panel.availableWidth >= 300 ? 2 : 1
            rowSpacing: 10
            uniformCellWidths: true

            Metric {
                caption: qsTr("LAeq")
                note: qsTr("since start")
                unit: "dB(A)"
                value: panel.point.leqADb
            }
            Metric {
                caption: qsTr("LAeq %1 min").arg(panel.point.shortLeqWindowMinutes || panel.windowMinutes)
                note: panel.point.shortLeqADb === null || panel.point.shortLeqADb === undefined ? qsTr("waiting for full interval") : qsTr("rolling")
                unit: "dB(A)"
                value: panel.point.shortLeqADb
            }
            Metric {
                caption: "LAF"
                note: qsTr("Fast")
                unit: "dB(A)"
                value: panel.point.fastADb
            }
            Metric {
                caption: "LAS"
                note: qsTr("Slow")
                unit: "dB(A)"
                value: panel.point.slowADb
            }
            Metric {
                objectName: "microphonePeakMetric"
                caption: qsTr("LC peak estimate")
                note: qsTr("interpolated, since start")
                unit: "dB(C)"
                value: panel.point.lcpeakInterpolatedEstimateDb
                visible: !panel.profileShowsPeak
            }
            Metric {
                objectName: "currentCFastMetric"
                caption: qsTr("LC Fast")
                note: qsTr("current level")
                unit: "dB(C)"
                value: panel.point.fastCDb
            }
            Metric {
                caption: "LAFmax"
                note: qsTr("since start")
                unit: "dB(A)"
                value: panel.point.fastMaximumADb
            }
            Metric {
                caption: "LZeq"
                note: qsTr("since start")
                unit: "dB(Z)"
                value: panel.point.leqZDb
            }
        }
        Label {
            Layout.fillWidth: true
            color: Material.color(Material.Amber)
            text: qsTr("C-weighted peak estimate has reached the 135 dB reference threshold.")
            visible: panel.profileRules.length === 0 && panel.point.lcpeakThresholdExceeded === true
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            color: panel.Material.secondaryTextColor
            text: qsTr("%1 Hz | %2 Pa/full scale | %3 committed frames").arg(panel.point.sampleRate).arg(panel.point.pascalsPerFullScale).arg(panel.point.committedFrames)
            wrapMode: Text.WordWrap
        }
    }

    component Metric: Frame {
        id: tile

        required property string caption
        property string note: ""
        required property string unit
        required property var value

        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.preferredHeight: Math.max(140, tile.font.pixelSize * 6)
        objectName: "liveMetric"
        padding: 12

        background: Rectangle {
            border.color: panel.outline
            color: panel.surface
            radius: 8
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 4

            Label {
                Layout.fillWidth: true
                font.bold: true
                objectName: "liveMetricCaption"
                text: tile.caption
                wrapMode: Text.WordWrap
            }
            Label {
                Accessible.name: tile.caption + ": " + text + " " + tile.unit
                Layout.fillHeight: true
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                color: panel.current ? tile.Material.foreground : tile.Material.secondaryTextColor
                font.pixelSize: 44
                fontSizeMode: Text.Fit
                minimumPixelSize: 18
                objectName: "liveMetricValue"
                text: panel.reading(tile.value)
                verticalAlignment: Text.AlignVCenter
            }
            Label {
                Layout.fillWidth: true
                color: tile.Material.secondaryTextColor
                text: tile.unit + (tile.note ? " | " + tile.note : "")
                wrapMode: Text.WordWrap
            }
        }
    }
}
