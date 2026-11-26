import QtQuick

// Local start, end and duration of a recording as one line of text.
QtObject {
    function durationText(seconds: real): string {
        const total = Math.round(seconds);
        const hours = Math.floor(total / 3600);
        const minutes = Math.floor((total % 3600) / 60);
        return hours > 0 ? qsTr("%1 h %2 min").arg(hours).arg(minutes) :
               minutes > 0 ? qsTr("%1 min %2 s").arg(minutes).arg(total % 60) : qsTr("%1 s").arg(total);
    }
    function span(startedUtc: string, endedUtc: string): string {
        const start = new Date(startedUtc);
        const end = new Date(endedUtc);
        if (isNaN(start.getTime()) || isNaN(end.getTime()))
            return qsTr("unavailable");
        const sameDay = start.toDateString() === end.toDateString();
        return qsTr("%1 – %2 · %3").arg(start.toLocaleString(Qt.locale(), Locale.ShortFormat))
            .arg(sameDay ? end.toLocaleTimeString(Qt.locale(), Locale.ShortFormat) :
                           end.toLocaleString(Qt.locale(), Locale.ShortFormat))
            .arg(durationText((end.getTime() - start.getTime()) / 1000));
    }
    // A recording that has not ended: its start and the time elapsed since.
    function running(startedUtc: string, nowMs: real): string {
        const start = new Date(startedUtc);
        if (isNaN(start.getTime()))
            return qsTr("unavailable");
        return qsTr("%1 · running %2").arg(start.toLocaleString(Qt.locale(), Locale.ShortFormat))
            .arg(durationText(Math.max(0, nowMs - start.getTime()) / 1000));
    }
}
