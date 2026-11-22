import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

// Warns when the calibrated input clips below the levels the profile limits require.
Design.Label {
    id: warning
    property var range: null
    readonly property var shortfalls: range && range.sufficient === false ? range.shortfalls || [] : []
    objectName: "measurementRangeWarning"
    Layout.fillWidth: true
    visible: shortfalls.length > 0
    wrapMode: Text.WordWrap
    color: Design.Theme.warning
    text: !visible ? "" : qsTr("Measurement range too small: the input clips at %1 dB SPL, but %2. Reduce the input gain, then calibrate again.")
        .arg(Number(range.clipLevelDb).toFixed(1))
        .arg(shortfalls.map(function(entry: var): string {
            return qsTr("%1 needs %2 dB").arg(entry.label).arg(Number(entry.requiredDb).toFixed(1));
        }).join(qsTr(" and ")))
    Accessible.role: Accessible.AlertMessage
    Accessible.name: text
}
