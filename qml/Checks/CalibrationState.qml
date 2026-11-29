import QtQuick

// The calibration of a prepared point against its live measurement chain. Recorded points carry no live state;
// their frozen pre-check is "documented" or "missing".
QtObject {
    id: state
    // The live state of a prepared point; empty for a recorded one, which only has its frozen pre-check status.
    property string calibrationState: ""
    property string preCheckStatus: ""
    property string calibrationChanges: ""
    property string calibrationUtc: ""
    property bool quickAlignment: false

    readonly property string kind: state.calibrationState.length > 0 ? state.calibrationState :
        state.preCheckStatus === "missing" ? "missing" : "calibrated"
    readonly property bool calibrated: state.kind === "calibrated"
    readonly property string label: state.kind === "calibrated" ? qsTr("Calibrated") :
        state.kind === "outdated" ? qsTr("Calibration outdated") : qsTr("Not calibrated")
    // The reason a calibration does not apply, or how old the one that applies is.
    readonly property string summary: {
        if (state.kind === "calibrated") {
            const age = state.ageText(state.calibrationUtc);
            return age.length > 0 ? qsTr("Calibrated · measurement chain unchanged · %1").arg(age) :
                qsTr("Calibrated · measurement chain unchanged");
        }
        if (state.kind === "outdated") {
            return state.calibrationChanges.length > 0 ?
                qsTr("Calibration outdated · %1 · calibrate again").arg(state.calibrationChanges) :
                qsTr("Calibration outdated · calibrate again");
        }
        return state.quickAlignment ?
            qsTr("Not calibrated · the quick alignment is not a documented calibration · calibrate with the guided check") :
            qsTr("Not calibrated");
    }

    function ageText(iso: string): string {
        const time = new Date(iso).getTime();
        if (iso.length === 0 || isNaN(time))
            return "";
        const minutes = Math.max(0, Math.floor((Date.now() - time) / 60000));
        if (minutes < 60)
            return qsTr("%n min ago", "", minutes);
        const hours = Math.floor(minutes / 60);
        return hours < 48 ? qsTr("%n h ago", "", hours) : qsTr("%n d ago", "", Math.floor(hours / 24));
    }
}
