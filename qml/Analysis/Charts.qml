import QtQuick
import OpenForkMeasure.Charts

ChartLayout {
    equalizerComponent: Component { EQPoints {} }
    calculatorComponent: Component { Calculator {} }
    // The first entry is the first-start and reset layout of the analysis.
    factoryPresets: [{
        id: "standard",
        name: qsTr("Standard"),
        layout: {orientation: "vertical", ratio: 0.8,
                 first: {orientation: "horizontal", ratio: 0.72, first: {chart: 0}, second: {chart: 1}},
                 second: {chart: 2}},
        charts: [{type: "Spectrum"},
                 {type: "Numeric", rows: 3, columns: 1,
                  "0/0/type": "Gain", "0/0/curve": "A", "0/0/time": "Slow", "0/0/mode": 1,
                  "1/0/type": "Peak", "1/0/curve": "C", "1/0/time": "Fast", "1/0/mode": 1,
                  "2/0/type": "Leq Raster", "2/0/curve": "A", "2/0/time": " 30 min", "2/0/mode": 1},
                 {type: "Timeline", showA: true, showC: true}]
    }]
}
