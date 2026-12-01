pragma ComponentBehavior: Bound
import QtQuick
import OpenForkMeasure.Charts

ChartLayout {
    // The first entry is the first-start and reset layout of the analysis.
    factoryPresets: [
        {
            id: "standard",
            name: qsTr("Standard"),
            node: {
                orientation: "vertical",
                ratio: 0.8,
                first: {
                    orientation: "horizontal",
                    ratio: 0.72,
                    first: {
                        orientation: "vertical",
                        ratio: 0.57,
                        first: {
                            chart: 0
                        },
                        second: {
                            chart: 1
                        }
                    },
                    second: {
                        chart: 2
                    }
                },
                second: {
                    chart: 3
                }
            },
            charts: [
                {
                    type: "Spectrum"
                },
                {
                    type: "Spectrogram",
                    historySeconds: 12
                },
                {
                    type: "Numeric",
                    rows: 3,
                    columns: 1,
                    "0/0/type": "RMS",
                    "0/0/curve": "A",
                    "0/0/time": "Slow",
                    "0/0/mode": 1,
                    "1/0/type": "Peak",
                    "1/0/curve": "C",
                    "1/0/time": "Fast",
                    "1/0/mode": 1,
                    "1/0/threshold": 135,
                    "2/0/type": "Leq Raster",
                    "2/0/curve": "A",
                    "2/0/time": " 30 min",
                    "2/0/mode": 1
                },
                {
                    type: "Timeline"
                }
            ]
        }
    ]

    equalizerComponent: Component {
        EQPoints {
        }
    }
    calculatorComponent: Component {
        Calculator {
        }
    }
}
