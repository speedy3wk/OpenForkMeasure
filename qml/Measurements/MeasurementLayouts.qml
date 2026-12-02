import QtQuick
import OpenForkMeasure

// Standard layouts of the measurement views, one per profile. Live shows the profile's values in a
// 2x2 grid with its leading rule as one large tile beside it; History shows one row of the
// profile's recorded values. The timeline is below in both.
QtObject {
    id: layouts

    readonly property int maximumCells: 6
    readonly property int minimumCells: 3

    function meter(type: string, curve: string, time: string, maximum: bool): var {
        return {
            type: type,
            curve: curve,
            time: time,
            maximum: maximum,
            interpolated: false
        };
    }

    // Level meters that complete the profile's values; strings are metrics read from the archive.
    function extras(kind: string, history: bool): list<var> {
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
        if (kind === "occupational")
            return [slowA, peakC, fastA, leq10];
        if (kind === "audience")
            return [slowA, peakC, leq10, fastC];
        return [fastA, slowA, peakC, leq10, raster30, fastC];
    }

    // The table has no empty tiles, so the grid must be filled completely.
    function numeric(cells: list<var>, wantedColumns: int): var {
        if (cells.length === 5)
            cells.pop();
        const columns = wantedColumns > 0 ? Math.min(wantedColumns, cells.length) : cells.length % 3 === 0 ? 3 : Math.min(2, cells.length);
        const chart = {
            type: "Numeric",
            rows: Math.ceil(cells.length / columns),
            columns: columns
        };
        cells.forEach(function (cell: var, index: int): void {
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
    function preset(id: string, name: string, tree: var, charts: list<var>): var {
        return {
            id: id,
            name: name,
            node: tree,
            charts: charts
        };
    }

    // Numeric tiles above the timeline; charts are 0 numeric, 1 timeline.
    function stacked(id: string, name: string, cells: list<var>, columns: int, ratio: real): var {
        const numeric = layouts.numeric(cells, columns);
        return layouts.preset(id, name, {
            orientation: "vertical",
            ratio: ratio,
            first: {
                chart: 0
            },
            second: {
                chart: 1
            }
        }, [numeric,
            {
                type: "Timeline"
            }
        ]);
    }

    // Live: the profile's values in a 2x2 grid, the leading rule as one large tile beside it, the timeline below.
    function withLead(id: string, name: string, cells: list<var>, lead: var): var {
        return layouts.preset(id, name, {
            orientation: "vertical",
            ratio: 0.5,
            first: {
                orientation: "horizontal",
                ratio: 0.66,
                first: {
                    chart: 0
                },
                second: {
                    chart: 2
                }
            },
            second: {
                chart: 1
            }
        }, [layouts.numeric(cells, 2),
            {
                type: "Timeline"
            },
            layouts.numeric([lead], 1)]);
    }

    // Rolling and clock window rules show a window; the others are totals or maxima.
    function isWindowRule(rule: var): bool {
        return String(rule.metric).startsWith("rolling") || String(rule.metric).startsWith("clock");
    }

    function keyOf(cell: var): string {
        return [cell.type, cell.curve, cell.time, cell.maximum, cell.interpolated].join("|");
    }

    // Adds the usable cells in order until the limit is reached; repeated tiles are skipped.
    function fill(cells: var, candidates: var, limit: int): void {
        candidates.forEach(function (cell: var): void {
            if (cell && cells.length < limit && !cells.some(function (known: var): bool {
                return layouts.keyOf(known) === layouts.keyOf(cell);
            }))
                cells.push(cell);
        });
    }

    // profile: the active profile or {}; backend maps rule values to tiles.
    function presets(profile: var, history: bool, backend: WorkspaceProxy): list<var> {
        const kind = !profile || !profile.id ? "" : profile.kind === "audience" || profile.kind === "occupational" ? profile.kind : "custom";
        const rules = (profile && profile.assessmentRules || []);
        const toMeter = function (cell: var): var {
            if (typeof cell !== "string")
                return cell;
            const meter = backend.meterConfiguration(cell, 0);
            return meter.type ? meter : null;
        };
        // A window rule shows its maximum or its running window.
        const ruleMeter = function (rule: var, maximumWindow: bool): var {
            const meter = backend.meterConfiguration(rule.metric, Number(rule.windowMinutes) || 0);
            if (!meter.type)
                return null;
            if (isWindowRule(rule))
                meter.maximum = maximumWindow;
            return meter;
        };

        if (history) {
            // Each window rule is also shown at the cursor, next to its recorded maximum.
            const cells = [];
            layouts.fill(cells, rules.map(function (rule: var): var {
                return ruleMeter(rule, true);
            }), layouts.maximumCells);
            layouts.fill(cells, rules.filter(isWindowRule).map(function (rule: var): var {
                return ruleMeter(rule, false);
            }), layouts.maximumCells);
            layouts.fill(cells, layouts.extras(kind, true).map(toMeter), kind === "" ? layouts.maximumCells : layouts.minimumCells);
            const oneRow = cells.length <= 4;
            return [layouts.stacked("standard", qsTr("Standard"), cells, oneRow ? cells.length : 3, oneRow ? 0.25 : 0.4)];
        }

        const toolbox = layouts.extras(kind, false).map(toMeter);
        const ruleTiles = rules.map(function (rule: var): var {
            return ruleMeter(rule, false);
        });
        const windowRule = rules.find(isWindowRule);
        const lead = (windowRule ? ruleMeter(windowRule, false) : null) || ruleTiles.find(function (meter: var): bool {
            return !!meter && meter.type !== "Peak" && !meter.maximum;
        }) || (kind === "occupational" ? toMeter("lex8hDb") : null);
        if (!lead) {
            const cells = [];
            layouts.fill(cells, ruleTiles.concat(toolbox), layouts.maximumCells);
            return cells.length ? [layouts.stacked("standard", qsTr("Standard"), cells, 0, 0.55)] : [];
        }
        const notLead = function (meter: var): bool {
            return !!meter && layouts.keyOf(meter) !== layouts.keyOf(lead);
        };
        const supplements = (kind === "occupational" ? ["laeDb", "lcpeakInterpolatedEstimateDb", "slowMaximumADb"] : ["lcpeakInterpolatedEstimateDb", "fastMaximumADb"]).map(toMeter);
        const cells = [];
        // First row: the profile's recorded maxima; second row: the levels now.
        layouts.fill(cells, rules.map(function (rule: var): var {
            return ruleMeter(rule, true);
        }).filter(notLead), 2);
        layouts.fill(cells, supplements.filter(notLead), 2);
        const shortTerm = layouts.meter(lead.type === "Leq Raster" ? "Leq" : "RMS", "A", lead.type === "Leq Raster" ? " 10 min" : "Slow", false);
        layouts.fill(cells, [shortTerm, layouts.meter("Peak", "C", "Fast", false)].concat(toolbox), 4);
        return [layouts.withLead("standard", qsTr("Standard"), cells, lead)];
    }
}
