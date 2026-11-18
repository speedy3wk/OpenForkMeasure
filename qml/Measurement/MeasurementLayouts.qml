import QtQuick

// First-start layouts of the measurement views. Each profile gets its rule
// values first, followed by values that are useful in practice for its kind.
QtObject {
    id: layouts

    readonly property int maximumCells: 6

    function osm(type: string, curve: string, time: string): var {
        return {type: type, curve: curve, time: time};
    }

    function extras(kind: string, history: bool, detail: bool): var {
        const slowA = layouts.osm("RMS", "A", "Slow");
        const fastA = layouts.osm("RMS", "A", "Fast");
        const fastC = layouts.osm("RMS", "C", "Fast");
        const peakC = layouts.osm("Peak", "C", "Fast");
        const leq10 = layouts.osm("Leq", "A", " 10 min");
        const raster30 = layouts.osm("Leq Raster", "A", " 30 min");
        if (history) {
            if (kind === "audience")
                return ["leqADb", "leqCDb", "fastMaximumADb", "slowMaximumADb", "sampledPeakCDb",
                        "lcpeakInterpolatedEstimateDb"];
            if (kind === "occupational")
                return ["leqADb", "laeDb", "lex8hDb", "sampledPeakCDb", "fastMaximumADb"];
            return ["leqADb", "leqCDb", "fastMaximumADb", "sampledPeakCDb"];
        }
        // Observation and recording share the live layout, so the extras are
        // level meters that show values in both; recording totals stay in History.
        if (detail)
            return [slowA, peakC, leq10, raster30];
        if (kind === "occupational")
            return [slowA, fastA, peakC, leq10];
        if (kind === "audience")
            return [slowA, fastC, peakC, leq10];
        return [fastA, slowA, peakC, leq10, raster30, fastC];
    }

    function offered(cell: var, options: var): bool {
        return options.some(function(option: var): bool {
            return typeof cell === "string" ? !option.meterType && option.id === cell :
                option.meterType === cell.type;
        });
    }

    // The table has no empty tiles, so the grid must be filled completely.
    function numeric(cells: var): var {
        if (cells.length === 5)
            cells.pop();
        const columns = cells.length % 3 === 0 ? 3 : Math.min(2, cells.length);
        const chart = {type: "Numeric", rows: Math.ceil(cells.length / columns), columns: columns,
                       profileMetricsInitialized: true};
        cells.forEach(function(cell: var, index: int): void {
            const key = Math.floor(index / columns) + "/" + (index % columns) + "/";
            if (typeof cell === "string") {
                chart[key + "metric"] = cell;
            } else {
                chart[key + "metric"] = "";
                chart[key + "type"] = cell.type;
                chart[key + "curve"] = cell.curve;
                chart[key + "time"] = cell.time;
                chart[key + "mode"] = 1;
            }
        });
        return chart;
    }

    function layout(id: string, name: string, cells: var, showC: bool): var {
        return {id: id, name: name,
                layout: {orientation: "vertical", ratio: 0.55, first: {chart: 0}, second: {chart: 1}},
                charts: [layouts.numeric(cells), {type: "Timeline", showA: true, showC: showC}]};
    }

    // profile: the active profile or {}; options: the metric options of the view.
    function presets(profile: var, history: bool, options: var): var {
        const kind = !profile || !profile.id ? "" :
            profile.kind === "audience" || profile.kind === "occupational" ? profile.kind : "custom";
        const ruleMetrics = (profile && profile.assessmentRules || []).map(function(rule: var): string {
            return rule.metric;
        });
        const build = function(detail: bool): var {
            const cells = [];
            const keys = [];
            ruleMetrics.concat(layouts.extras(kind, history, detail)).forEach(function(cell: var): void {
                const key = typeof cell === "string" ? cell : cell.type + cell.curve + cell.time;
                if (cells.length < layouts.maximumCells && !keys.includes(key) && layouts.offered(cell, options)) {
                    keys.push(key);
                    cells.push(cell);
                }
            });
            return cells;
        };
        const showC = kind !== "occupational";
        const standard = build(false);
        const result = standard.length ? [layouts.layout("standard", qsTr("Standard"), standard, showC)] : [];
        if (!history && kind !== "") {
            const detail = build(true);
            if (detail.length)
                result.push(layouts.layout("observation", qsTr("Observation detail"), detail, showC));
        }
        return result;
    }
}
