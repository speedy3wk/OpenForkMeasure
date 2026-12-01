import QtQuick
import QtQuick.Layouts
import OpenForkMeasure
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
    text: {
        if (!visible)
            return "";
        const labels = [];
        for (let i = 0; i < shortfalls.length; ++i) {
            labels.push(qsTr("%1 needs %2 dB").arg(shortfalls[i].label)
                .arg(Formatter.number(Number(shortfalls[i].requiredDb), 1)));
        }
        return qsTr("Measurement range too small: the input clips at %1 dB SPL, but %2. Reduce the input gain, then calibrate again.")
            .arg(Formatter.number(Number(range.clipLevelDb), 1)).arg(labels.join(qsTr(" and ")));
    }
    Accessible.role: Accessible.AlertMessage
    Accessible.name: text
}
