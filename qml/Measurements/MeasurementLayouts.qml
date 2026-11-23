import QtQuick
import OpenForkMeasure

// First-start layouts of the measurement views: numeric tiles with the
// profile's rule values first, then level meters useful in practice for its kind.
QtObject {
    id: layouts

    readonly property int maximumCells: 6

    function meter(type: string, curve: string, time: string, maximum: bool): var {
        return {type: type, curve: curve, time: time, maximum: maximum, interpolated: false};
    }

    function extras(kind: string, history: bool, detail: bool): list<var> {
        const slowA = layouts.meter("RMS", "A", "Slow", false);
        const fastA = layouts.meter("RMS", "A", "Fast", false);
        const fastC = layouts.meter("RMS", "C", "Fast", false);
        const peakC = layouts.meter("Peak", "C", "Fast", false);
        const leq10 = layouts.meter("Leq", "A", " 10 min", false);
        const raster30 = layouts.meter("Leq Raster", "A", " 30 min", false);
        if (history) {
            // Level meters read the archive at the History cursor; the recorded values follow.
            if (kind === "audience")
                return [slowA, "leqADb", "fastMaximumADb", "lcpeakInterpolatedEstimateDb", "leqCDb", "slowMaximumADb"];
            if (kind === "occupational")
                return ["leqADb", "laeDb", "lex8hDb", "lcpeakInterpolatedEstimateDb", "slowMaximumADb", fastA];
            return [slowA, "leqADb", "leqCDb", "fastMaximumADb", "lcpeakInterpolatedEstimateDb"];
        }
        if (detail)
            return [slowA, peakC, leq10, raster30];
        if (kind === "occupational")
            return [slowA, fastA, peakC, leq10];
        if (kind === "audience")
            return [slowA, fastC, peakC, leq10];
        return [fastA, slowA, peakC, leq10, raster30, fastC];
    }

    // The table has no empty tiles, so the grid must be filled completely.
    function numeric(cells: list<var>): var {
        if (cells.length === 5)
            cells.pop();
        const columns = cells.length % 3 === 0 ? 3 : Math.min(2, cells.length);
        const chart = {type: "Numeric", rows: Math.ceil(cells.length / columns), columns: columns};
        cells.forEach(function(cell: var, index: int): void {
            const key = Math.floor(index / columns) + "/" + (index % columns) + "/";
            chart[key + "type"] = cell.type;
            chart[key + "curve"] = cell.curve;
            if (cell.time)
                chart[key + "time"] = cell.time;
            chart[key + "maximum"] = cell.maximum;
            chart[key + "interpolated"] = cell.interpolated;
            chart[key + "mode"] = 1;
        });
        return chart;
    }

    // The timeline shows the profile's curves by default.
    function layout(id: string, name: string, cells: list<var>): var {
        return {id: id, name: name,
                layout: {orientation: "vertical", ratio: 0.55, first: {chart: 0}, second: {chart: 1}},
                charts: [layouts.numeric(cells), {type: "Timeline"}]};
    }

    // Rolling and clock window rules show a window; the others are totals or maxima.
    function isWindowRule(rule: var): bool {
        return String(rule.metric).startsWith("rolling") || String(rule.metric).startsWith("clock");
    }

    // profile: the active profile or {}; backend maps rule values to tiles.
    function presets(profile: var, history: bool, backend: WorkspaceProxy): list<var> {
        const kind = !profile || !profile.id ? "" :
            profile.kind === "audience" || profile.kind === "occupational" ? profile.kind : "custom";
        const toMeter = function(cell: var): var {
            if (typeof cell !== "string")
                return cell;
            const meter = backend.meterConfiguration(cell, 0);
            return meter.type ? meter : null;
        };
        const ruleMeters = (profile && profile.assessmentRules || []).map(function(rule: var): var {
            const meter = backend.meterConfiguration(rule.metric, Number(rule.windowMinutes) || 0);
            // Live shows the running window; its maximum is the History reading.
            if (meter.type && isWindowRule(rule))
                meter.maximum = history;
            return meter.type ? meter : null;
        });
        // History also shows each window rule at the cursor, next to its recorded maximum.
        const cursorMeters = !history ? [] : (profile && profile.assessmentRules || []).filter(isWindowRule).map(
            function(rule: var): var {
                const meter = backend.meterConfiguration(rule.metric, Number(rule.windowMinutes) || 0);
                return meter.type ? Object.assign({}, meter, {maximum: false}) : null;
            });
        const build = function(detail: bool): list<var> {
            const cells = [];
            const keys = [];
            ruleMeters.concat(cursorMeters, layouts.extras(kind, history, detail).map(toMeter)).forEach(function(cell: var): void {
                if (!cell)
                    return;
                const key = [cell.type, cell.curve, cell.time, cell.maximum, cell.interpolated].join("|");
                if (cells.length < layouts.maximumCells && !keys.includes(key)) {
                    keys.push(key);
                    cells.push(cell);
                }
            });
            return cells;
        };
        const standard = build(false);
        const result = standard.length ? [layouts.layout("standard", qsTr("Standard"), standard)] : [];
        if (!history && kind !== "") {
            const detail = build(true);
            if (detail.length)
                result.push(layouts.layout("observation", qsTr("Observation detail"), detail));
        }
        return result;
    }
}
