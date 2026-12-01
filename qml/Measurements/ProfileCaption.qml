import QtQuick

// One-line descriptions of measurement profiles, shared by the profile library and the profile chooser.
QtObject {
    property var metrics: []
    function ruleSummary(profile: var): string {
        const rules = profile.assessmentRules || [];
        if (!rules.length)
            return qsTr("No limits");
        return rules.map(function(rule: var): string {
            const metric = metrics.find(function(entry: var): bool { return entry.id === rule.metric; });
            return qsTr("%1 %2 %3 %4").arg(
                rule.label || (metric ? metric.label : rule.metric),
                rule.comparison === "less-than" ? "<" : "\u2264",
                rule.limitDb,
                rule.unit || (metric ? metric.unit : "dB"));
        }).join(" · ");
    }
    function caption(profile: var): string {
        if (profile.saved)
            return ruleSummary(profile);
        if (profile.id === "custom")
            return qsTr("Your own limits, or record without limits");
        return profile.scope || "";
    }
}
