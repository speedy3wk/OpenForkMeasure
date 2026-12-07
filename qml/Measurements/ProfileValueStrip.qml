import QtQuick
import OpenForkMeasure
import OpenForkMeasure.Design as Design

// The values of one point's profile rules at a glance, each as value / limit with
// its status light, plus the location correction that changes what they mean.
Flow {
    id: root

    // The rules of one assessed point and the location correction applied to it.
    property var rules: []
    property var correction: ({})
    readonly property var items: {
        const items = root.rules.map(function (rule: var): var {
            const value = rule.currentDb !== undefined && rule.currentDb !== null ? rule.currentDb : rule.observedDb;
            const shown = value === undefined || value === null || !isFinite(Number(value)) ? "—" : Formatter.number(Number(value), 1);
            const limit = Number(rule.limitDb);
            // The strip shows the current sliding value; the rule label names the assessed maximum.
            const rolling = (rule.metric === "rollingLeqADb" || rule.metric === "rollingLeqCDb") && Number(rule.windowMinutes) > 0;
            const label = rolling ? qsTr("L%1eq,%2 min").arg(rule.metric === "rollingLeqCDb" ? "C" : "A", rule.windowMinutes) : (rule.label || rule.metric);
            let text = qsTr("%1 %2 / %3 %4").arg(label, shown, isFinite(limit) ? Formatter.number(limit, limit % 1 === 0 ? 0 : 1) : "—", rule.unit || "dB");
            const details = rule.reason ? [rule.reason] : [];
            if (rule.window !== undefined) {
                // Clock windows: the running value carries the light; the deciding
                // completed window or certain lower bound is shown beside it.
                const assessed = Number(rule.observedDb);
                if (rule.assessedWindow === "complete" && isFinite(assessed) && rule.observedDb !== rule.currentDb)
                    text += qsTr(" · max %1").arg(Formatter.number(assessed, 1));
                else if (rule.assessedWindow === "observed-energy" && isFinite(assessed))
                    text += qsTr(" · ≥ %1").arg(Formatter.number(assessed, 1));
                const observedMinutes = Number(rule.window.currentObservedSeconds) / 60;
                if (rule.provisional && isFinite(observedMinutes))
                    details.push(qsTr("%1 of 30 min observed.").arg(Formatter.number(observedMinutes, 1)));
                const lowerBound = Number(rule.lowerBoundDb);
                if (rule.lowerBoundDb !== null && rule.lowerBoundDb !== undefined && isFinite(lowerBound))
                    details.push(qsTr("Window certainly ≥ %1 %2.").arg(Formatter.number(lowerBound, 1), rule.unit || "dB"));
                const budget = Number(rule.remainingBudgetDb);
                if (rule.remainingBudgetDb !== null && rule.remainingBudgetDb !== undefined && isFinite(budget))
                    details.push(qsTr("Remaining budget: %1 %2 average until the window ends.").arg(Formatter.number(budget, 1), rule.unit || "dB"));
            }
            return {
                status: rule.status === "over-limit" ? "error" : rule.status === "warning" ? "busy" : rule.status === "under-limit" ? "ready" : "idle",
                text: text,
                detail: details.join(" ")
            };
        });
        const correction = root.correction;
        if (correction && correction.enabled === true && correction.method === "transfer")
            items.push({
                status: "idle",
                detail: qsTr("Location correction applied to every weighting curve."),
                text: qsTr("Location correction from %1 to %2").arg(correction.measurementLocation || "", correction.referenceLocation || "")
            });
        return items;
    }
    // The narrowest width the strip can wrap to: its widest value.
    readonly property real minimumContentWidth: {
        let widest = 0;
        for (let index = 0; index < valueRepeater.count; ++index) {
            const item = valueRepeater.itemAt(index);
            if (item)
                widest = Math.max(widest, item.implicitWidth);
        }
        return widest;
    }

    spacing: 14

    Repeater {
        id: valueRepeater

        model: root.items

        Design.StatusIndicator {
            required property var modelData

            status: modelData.status
            text: modelData.text
            detail: modelData.detail
        }
    }
}
