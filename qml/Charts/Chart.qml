/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import OpenForkMeasure
import OpenForkMeasure.Plot as Plot
import OpenForkMeasure.Meters as SPL
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements

Item {
    id: chartview
    // Optional: a measurement view shows the chart without a properties bar.
    property PropertiesBar propertiesBar: null
    // The equalizer helper and the calculator live in the app module, so the
    // caller supplies them instead of this module depending on it.
    property Component equalizerComponent: null
    property Component calculatorComponent: null
    // The source list the chart draws from. The analysis uses the global list;
    // a measurement view supplies its own with the observed source.
    property SourceList sourceList: Sources
    // Numeric tiles may read another list than the plot, e.g. a measurement view's level source.
    property SourceList numericSourceList: sourceList
    // The chart types the type selector offers. The analysis offers every type;
    // a measurement view passes the profile's catalog instead.
    property var chartTypes: ["Spectrum", "Magnitude", "Phase", "Impulse", "Step", "Coherence",
                              "Group Delay", "Phase Delay", "Spectrogram", "Level", "Timeline",
                              "Numeric", "Crest Factor", "Nyquist"]
    property alias type: variablePlot.type
    property alias sourceId: numericGrid.sourceId
    property alias measurementsMode: numericGrid.measurementsMode
    property alias historyMode: numericGrid.historyMode
    property alias rules: numericGrid.rules
    property alias profileName: numericGrid.profileName
    property alias settings: variablePlot.settings
    property alias variableChart: variablePlot
    readonly property TimelinePlot timelinePlot: variablePlot.plot as TimelinePlot
    // Seconds under the mouse on a timeline; NaN while the mouse is elsewhere.
    readonly property real hoverSeconds: timelinePlot && opener.containsMouse ?
        timelinePlot.x2v(cursor.cursorX) : NaN
    readonly property bool supportsKeyboard: !!variablePlot.plot && variablePlot.plot.xLabel === "Hz"
    readonly property bool showKeyboard: supportsKeyboard && variablePlot.keyboardPosition !== 0
    readonly property real keyboardHeaderHeight: showKeyboard && variablePlot.keyboardPosition === 1 ? 36 : 0
    readonly property real keyboardHeight: showKeyboard
        ? Math.max(0, Math.min(40, height - keyboardHeaderHeight - 90))
        : 0

    function ownsProperties(object: var): bool {
        return object && (object === variablePlot.plot || numericGrid.ownsProperties(object));
    }

    function intervalText(seconds: real): string {
        if (!(seconds > 0))
            return "";
        const rounded = Number(seconds.toPrecision(6));
        return rounded >= 60 && rounded % 60 === 0 ? qsTr("%1 min").arg(rounded / 60)
                                                   : qsTr("%1 s").arg(rounded);
    }


    VariableChart {
        id: variablePlot
        anchors.fill: parent
        anchors.topMargin: chartview.showKeyboard && variablePlot.keyboardPosition === 1
                           ? chartview.keyboardHeaderHeight + chartview.keyboardHeight : 0
        anchors.bottomMargin: chartview.showKeyboard && variablePlot.keyboardPosition === 2
                              ? chartview.keyboardHeight : 0
        sources: chartview.sourceList
        darkMode: ApplicationAppearance.darkMode
        function applyTheme() {
            if (chartview.timelinePlot)
                chartview.timelinePlot.limitColor = Design.Theme.danger;
            if (variablePlot.plot) {
                variablePlot.plot.setPaletteColors(Design.Theme.chartBackground, Design.Theme.chartText,
                                                   Design.Theme.chartGrid, Design.Theme.chartCenterLine,
                                                   Design.Theme.chartCursor);
                variablePlot.plot.setAxisFontSize(Design.Theme.chartAxisFontSize);
            }
        }
        onDarkModeChanged: Qt.callLater(applyTheme)
        Connections {
            target: Design.Theme
            function onPaletteChanged() { Qt.callLater(variablePlot.applyTheme); }
        }

        // The opener and theme helpers need the fully constructed chart item.
        Component.onCompleted: {
            initOpener();
            applyTheme();
        }
        Connections {
            target: variablePlot.plot

            function onRendererErrorChanged() {
                if (variablePlot.plot.rendererError) {
                    Notifier.showError(variablePlot.plot.rendererError);
                }
            }
        }
        Connections {
            target: Sources
            function onPostItemRemoved() {
                gcTimer.running = true;
            }
            function onSelectedChanged() {
                variablePlot.updateHelper();
            }
        }
        Timer {
            id: gcTimer
            interval: 100
            running: false
            repeat: false
            onTriggered: {
                gc();
            }
        }

        onTypeChanged: function() {
            initOpener();
            updateHelper();
            applyTheme();
        }

        function updateHelper() {
            helper.active = false;
            switch (type) {
                case "Magnitude":
                    let selectedSource = Sources.selected;
                    if (selectedSource && selectedSource.objectName === "Equalizer") {
                        helper.equalizer = selectedSource;
                        helper.active = true;
                    }
                break;
            }
        }

        function initOpener() {
            opener.propertiesComponent = null;
            switch(type) {
            case "Spectrum":
                opener.propertiesComponent = rtaProperties;
                break;
            case "Magnitude":
                opener.propertiesComponent = magnitudeProperties;
                break;
            case "Phase":
                opener.propertiesComponent = phaseProperties;
                break;
            case "Group Delay":
                opener.propertiesComponent = groupDelayProperties;
                break;
            case "Phase Delay":
                opener.propertiesComponent = phaseDelayProperties;
                break;
            case "Impulse":
                opener.propertiesComponent = impulseProperties;
                break;
            case "Step":
                opener.propertiesComponent = stepProperties;
                break;
            case "Coherence":
                opener.propertiesComponent = coherenceProperties;
                break;
            case "Spectrogram":
                opener.propertiesComponent = spectrogramProperties;
                break;
            case "Crest Factor":
                opener.propertiesComponent = crestFactorProperties;
                break;
            case "Nyquist":
                opener.propertiesComponent = nyquistProperties;
                break;
            case "Level":
                opener.propertiesComponent = levelProperties;
                break;
            case "Timeline":
                opener.propertiesComponent = timelineProperties;
                break;
            }
        }
    }

    PianoKeyboard {
        id: piano
        objectName: "analysisPianoKeyboard"
        chart: chartview.variableChart
        x: 0
        y: variablePlot.keyboardPosition === 1 ? chartview.keyboardHeaderHeight : chartview.height - height
        width: chartview.width
        height: chartview.keyboardHeight
        visible: chartview.showKeyboard && height > 0
        Accessible.name: qsTr("Frequency piano keyboard")
        Accessible.description: qsTr("RMS bands and spectral bin peaks use the visible Spectrum traces")

        function applyTheme(): void {
            piano.setKeyColors(Design.Theme.pianoWhiteKey, Design.Theme.pianoBlackKey,
                               Design.Theme.pianoKeyBorder, Design.Theme.pianoKeyLabel);
            piano.setKeyLabelFontSize(Design.Theme.pianoKeyLabelFontSize);
        }
        // Apply font metrics once the native piano item exists.
        Component.onCompleted: piano.applyTheme()
        Connections {
            target: Design.Theme
            function onPaletteChanged(): void { piano.applyTheme(); }
        }

        MouseArea {
            id: pianoHover
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.NoButton
            onPositionChanged: function(mouse) { piano.hoverX = mouse.x; }
            onExited: piano.hoverX = -1
        }
        Design.ToolTip.visible: pianoHover.containsMouse && piano.descriptionAt(pianoHover.mouseX) !== ""
        Design.ToolTip.delay: 350
        Design.ToolTip.text: {
            piano.revision;
            return piano.descriptionAt(pianoHover.mouseX);
        }
    }

    MultiPointTouchArea {
        id: touchArea
        anchors.fill: variablePlot
        mouseEnabled: false

        readonly property int gestureNone  : 0;
        readonly property int gestureZoomX  : 1;
        readonly property int gestureZoomY  : 2;
        readonly property int gestureZoomXY : 3;
        readonly property int gestureMoveX  : 4;
        readonly property int gestureMoveY  : 5;
        readonly property int gestureMoveXY : 6;

        property int gesture: gestureNone;
        touchPoints: [
            TouchPoint { id: touchPoint1 },
            TouchPoint { id: touchPoint2 }
        ]
        onReleased: function(e) {
            if (gesture === gestureNone && touchPoint1.pressed && !touchPoint2.pressed) {
                opener.openCalculator();
                opener.mouseButtonClicked = Qt.NoButton;
            }

            gesture = gestureNone;
        }

        onGestureStarted: function (gestureEvent) {

            let directionIndexForPoint = function (point) {
                let direction = Qt.point(point.x - point.startX, point.startY - point.y);
                let alpha = Math.atan2(direction.y, direction.x) * 180 / Math.PI;
                if (alpha < 0) {
                    alpha += 360;
                }
                let directionIndex = Math.round((alpha / 45) % 8);
                if (directionIndex === 8) {
                    directionIndex = 0;
                }
                return directionIndex;
            }

            if (variablePlot.plot && gestureEvent.touchPoints.length === 2) {
                let p1 = gestureEvent.touchPoints[0];
                let p2 = gestureEvent.touchPoints[1];

                let di1 = directionIndexForPoint(p1);
                let di2 = directionIndexForPoint(p2);

                let gestrureMatrix = [
                        [gestureMoveX, 0, 0, 0, gestureZoomX, 0, 0, 0],
                        [0, gestureMoveXY, 0, 0, 0, gestureZoomXY, 0, 0],
                        [0, 0, gestureMoveY, 0, 0, 0, gestureZoomY, 0],
                        [0, 0, 0, gestureMoveXY, 0, 0, 0, gestureZoomXY],
                        [gestureZoomX, 0, 0, 0, gestureMoveX, 0, 0, 0],
                        [0, gestureZoomXY, 0, 0, 0, gestureMoveXY, 0, 0],
                        [0, 0, gestureZoomY, 0, 0, 0, gestureMoveY, 0],
                        [0, 0, 0, gestureZoomXY, 0, 0, 0, gestureMoveXY]
                    ];

                let currentGesture = gestrureMatrix[di1][di2];
                if (touchArea.gesture === gestureNone) {
                    //begin gesture;
                    gesture = currentGesture;
                    variablePlot.plot.beginGesture();
                }

                if (currentGesture !== touchArea.gesture) {
                    return;
                }

                let base1 = Qt.point(p1.startX, p1.startY);
                let base2 = Qt.point(p2.startX, p2.startY);
                let base = Qt.point(
                        (p1.startX + p2.startX) / 2,
                        (p1.startY + p2.startY) / 2
                );
                let touchPoint1 = Qt.point(p1.x, p1.y);
                let touchPoint2 = Qt.point(p2.x, p2.y);
                let move = Qt.point(0, 0);
                let scale = Qt.point(1, 1);

                switch (gesture) {
                    case gestureZoomX:
                        scale.x = Math.abs(base1.x - base2.x) / parseFloat(Math.abs(touchPoint1.x - touchPoint2.x));
                        break;
                    case gestureZoomY:
                        scale.y = Math.abs(base1.y - base2.y) / parseFloat(Math.abs(touchPoint1.y - touchPoint2.y));
                        break;
                    case gestureZoomXY:
                        scale.x = Math.abs(base1.x - base2.x) / parseFloat(Math.abs(touchPoint1.x - touchPoint2.x));
                        scale.y = Math.abs(base1.y - base2.y) / parseFloat(Math.abs(touchPoint1.y - touchPoint2.y));
                        break;
                    case gestureMoveX:
                        move.x = touchPoint1.x - base1.x;
                        break;
                    case gestureMoveY:
                        move.y = base1.y - touchPoint1.y;
                        break;
                    case gestureMoveXY:
                        move.x = touchPoint1.x - base1.x;
                        move.y = base1.y - touchPoint1.y;
                        break;
                }
                variablePlot.plot.applyGesture(base, move, scale);
            }
        }

        PropertiesOpener {
            id: opener
            propertiesBar: chartview.propertiesBar
            property int mouseButtonClicked: Qt.NoButton
            pushObject: variablePlot.plot;
            enabled: variablePlot.plot
            cursorShape: Qt.CrossCursor;
            hoverEnabled: true
            onEntered: cursor.visible = true
            onExited: cursor.visible = false
            acceptedButtons: Qt.LeftButton | Qt.RightButton

            onPressed: {
                if (pressedButtons & Qt.LeftButton) {
                    mouseButtonClicked = Qt.LeftButton;
                } else if (pressedButtons & Qt.RightButton) {
                    mouseButtonClicked = Qt.RightButton;
                }
            }

            onClicked: function(e) {
                if (mouseButtonClicked === Qt.LeftButton) {
                    open();
                } else if (mouseButtonClicked === Qt.RightButton) {
                    openCalculator();
                }
            }

            onDoubleClicked: {
                variablePlot.plot.resetAxis();
            }

            onWheel: function (e) {

                if (e.modifiers === Qt.NoModifier) {

                    let d = Math.max(Math.abs(e.angleDelta.x), Math.abs(e.angleDelta.y));

                    if (d >= 120) {
                        let base = Qt.point(e.x, e.y);
                        let move = Qt.point(0.0, 0.0);
                        let scale = Qt.point(1.0, 1.0);
                        move = Qt.point(e.angleDelta.x / 8, e.angleDelta.y / 8);

                        variablePlot.plot.beginGesture();
                        variablePlot.plot.applyGesture(base, move, scale);

                        e.accepted = true;
                    }
                }
            }

            function openCalculator() {
                var obj = {};
                switch(type) {
                    case "Spectrum":
                    case "Magnitude":
                    case "Phase":
                    case "Group Delay":
                    case "Phase Delay":
                    case "Coherence":
                    case "Spectrogram":
                    case "Crest Factor":
                        obj.frequency = variablePlot.plot.x2v(opener.mouseX);
                        break;
                    case "Impulse":
                    case "Step":
                        obj.time = Math.abs(variablePlot.plot.x2v(opener.mouseX));
                        break
                    case "Nyquist":
                    case "Level":
                        return;
                }
                if (chartview.propertiesBar)
                    chartview.propertiesBar.open(obj, calculatorProperties);
            }
        }
    }
    // Cursor readout: a plate with the values on top, so they stay legible
    // over traces and grid lines in both themes.
    Rectangle {
        id: cursor
        objectName: "analysisCursor"
        property int xRight;
        property int xLeft;
        property int yTop;
        property int yBottom;
        property int cursorX : 0
        property int cursorY : 0
        readonly property alias text: readout.text

        implicitWidth: readout.implicitWidth + 2 * Design.Theme.spacingSmall
        implicitHeight: readout.implicitHeight + 2 * Design.Theme.spacingTiny
        radius: Design.Theme.radiusSmall
        color: Design.Theme.raised
        border.color: Design.Theme.border
        border.width: Design.Theme.borderWidth

        Design.Label {
            id: readout
            anchors.centerIn: parent
            textFormat: chartview.timelinePlot ? Text.StyledText : Text.PlainText
            text: {
                if (!variablePlot.plot)
                    return "";
                if (chartview.timelinePlot)
                    return chartview.timelinePlot.readoutText(cursor.cursorX, cursor.cursorY, Design.Theme.foreground);
                const frequency = variablePlot.plot.x2v(cursor.cursorX);
                let result = "%1".arg(Formatter.number(variablePlot.plot.y2v(cursor.cursorY), 2)) +
                    variablePlot.plot.yLabel + "\n" +
                    "%1".arg(Formatter.number(frequency, 2)) + variablePlot.plot.xLabel;
                if (chartview.showKeyboard && frequency >= variablePlot.plot.xmin && frequency <= variablePlot.plot.xmax)
                    result += "  " + variablePlot.frequencyNote(frequency, variablePlot.referencePitch);
                return result;
            }
        }

        xRight:  variablePlot.x + cursorX + ApplicationAppearance.cursorOffset + readout.fontInfo.pixelSize / 2
        xLeft:   variablePlot.x + cursorX - ApplicationAppearance.cursorOffset - cursor.width - readout.fontInfo.pixelSize / 2
        yTop:    variablePlot.y + cursorY - ApplicationAppearance.cursorOffset - cursor.height / 2
        yBottom: variablePlot.y + cursorY + ApplicationAppearance.cursorOffset + cursor.height / 2
        x: xRight < parent.width  - width  - 50 ? xRight : xLeft
        y: yTop   < 2 * height ? yBottom : yTop + 30 + height / 2 > parent.height ? yTop - height : yTop
        visible: variablePlot.plot && opener.containsMouse

        layer.enabled: true
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowHorizontalOffset: 0
            shadowVerticalOffset: 0
            blurMax: 2
            shadowBlur: 1
            shadowScale: 1
            shadowOpacity: 0.6
            shadowColor: Design.Theme.shadow
        }

        Connections {
            target: opener
            function onMouseXChanged() {
                var x = touchPoint2.pressed ? touchPoint1.startX : opener.mouseX;
                cursor.cursorX = x;
                if (variablePlot.plot) variablePlot.plot.setHelper(cursor.cursorX, cursor.cursorY);
            }
            function onMouseYChanged() {
                var y = touchPoint2.pressed ? touchPoint1.startY : opener.mouseY;
                cursor.cursorY = y;
                if (variablePlot.plot) variablePlot.plot.setHelper(cursor.cursorX, cursor.cursorY);
            }
            function onExited() {
                if (variablePlot.plot) variablePlot.plot.unsetHelper();
            }
        }
    }
    // Which line is which: each shown curve in its color, limits dashed.
    // Entries toggle their curve.
    Rectangle {
        id: timelineLegend
        objectName: "timelineLegend"
        readonly property TimelinePlot plot: chartview.timelinePlot
        readonly property bool multipleSources: !!plot && plot.legendSources.length > 1
        readonly property string interval: plot ? chartview.intervalText(plot.intervalSeconds) : ""
        x: 58
        y: 14
        z: 3
        width: Math.min(legendFlow.implicitWidth, Math.max(0, chartview.width - x - 160)) + 2 * Design.Theme.spacingSmall
        height: legendFlow.implicitHeight + 2 * Design.Theme.spacingTiny
        visible: plot !== null && variablePlot.type === "Timeline" && width > 60 &&
            plot.legendSources.length > 0
        radius: Design.Theme.radiusSmall
        color: Design.Theme.raised
        opacity: 0.92
        border.color: Design.Theme.border
        border.width: Design.Theme.borderWidth

        component LegendEntry: Item {
            id: entry
            property string text
            property color swatchColor
            property real swatchOpacity: 1
            property bool dashed: false
            property bool dot: false
            property bool enabledTrace: true
            property bool toggles: false
            signal toggled()
            implicitWidth: entryRow.implicitWidth
            implicitHeight: Math.max(entryLabel.implicitHeight, 20)
            opacity: enabledTrace ? 1 : 0.4
            Row {
                id: entryRow
                anchors.verticalCenter: parent.verticalCenter
                spacing: Design.Theme.spacingTiny
                Item {
                    width: entry.dot ? 10 : 18
                    height: 10
                    anchors.verticalCenter: parent.verticalCenter
                    visible: entry.dot || entry.swatchColor.a > 0
                    Rectangle {
                        visible: entry.dot
                        anchors.centerIn: parent
                        width: 8
                        height: 8
                        radius: Design.Theme.radiusSmall
                        color: entry.swatchColor
                    }
                    Row {
                        visible: !entry.dot
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: entry.dashed ? 3 : 0
                        Repeater {
                            model: entry.dashed ? 3 : 1
                            delegate: Rectangle {
                                width: entry.dashed ? 4 : 18
                                height: 2
                                color: entry.swatchColor
                                opacity: entry.swatchOpacity
                            }
                        }
                    }
                }
                Design.Label {
                    id: entryLabel
                    text: entry.text
                    font.pointSize: Design.Theme.fontSizeCaption
                    font.strikeout: !entry.enabledTrace
                    color: Design.Theme.foreground
                }
            }
            MouseArea {
                anchors.fill: parent
                enabled: entry.toggles
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: entry.toggled()
                Design.ToolTip.visible: entry.toggles && containsMouse
                Design.ToolTip.delay: 500
                Design.ToolTip.text: entry.enabledTrace ? qsTr("Hide trace") : qsTr("Show trace")
            }
        }

        Flow {
            id: legendFlow
            x: Design.Theme.spacingSmall
            y: Design.Theme.spacingTiny
            width: timelineLegend.width - 2 * Design.Theme.spacingSmall
            spacing: Design.Theme.spacingMedium
            // Shown curves, plus LAeq and LCeq as toggles; the picker in the
            // properties offers the rest.
            Repeater {
                model: timelineLegend.plot ? timelineLegend.plot.curveEntries : []
                delegate: LegendEntry {
                    required property timelineCurveEntry modelData
                    objectName: "timelineLegendCurve" + modelData.curve
                    visible: modelData.shown || modelData.curve <= 1
                    text: !modelData.running && modelData.curve <= 1 && timelineLegend.interval
                        ? modelData.name + "," + timelineLegend.interval : modelData.name
                    swatchColor: timelineLegend.multipleSources && modelData.curve <= 1
                        ? Color.rgba(Design.Theme.foreground.r, Design.Theme.foreground.g,
                            Design.Theme.foreground.b, modelData.color.a)
                        : modelData.color
                    enabledTrace: modelData.shown
                    toggles: true
                    onToggled: timelineLegend.plot.setCurveShown(modelData.curve, !modelData.shown)
                }
            }
            LegendEntry {
                objectName: "timelineLegendLimit"
                visible: timelineLegend.plot !== null && timelineLegend.plot.hasLimits
                text: qsTr("Limits")
                swatchColor: timelineLegend.plot ? timelineLegend.plot.limitColor : "transparent"
                dashed: true
            }
            LegendEntry {
                objectName: "timelineLegendCorrection"
                readonly property var applied: timelineLegend.plot ? timelineLegend.plot.locationCorrection : ({})
                visible: applied !== null && applied.enabled === true && applied.method === "transfer"
                text: qsTr("Location correction %1 → %2").arg(applied.measurementLocation || "")
                    .arg(applied.referenceLocation || "")
                swatchColor: "transparent"
            }
            Repeater {
                model: timelineLegend.multipleSources ? timelineLegend.plot.legendSources : []
                delegate: LegendEntry {
                    required property timelineLegendEntry modelData
                    text: modelData.name
                    swatchColor: modelData.color
                    dot: true
                }
            }
        }
    }
    Loader {
        id: helper
        property var equalizer
        anchors.fill: variablePlot
        active: false
        sourceComponent: chartview.equalizerComponent
        onLoaded: {
            if (item) {
                item.propertiesBar = chartview.propertiesBar;
                item.plot = variablePlot.plot;
                item.dataObject = helper.equalizer;
            }
        }
    }

    SPL.Grid {
        id: numericGrid
        propertiesBar: chartview.propertiesBar
        enabled: variablePlot.type == "Numeric"
        visible: variablePlot.type == "Numeric"
        anchors.topMargin: 44

        sourceList: chartview.numericSourceList
        settings: chartview.settings
    }

    DropDown {
        objectName: "analysisChartType"
        anchors.top: parent.top
        anchors.right: parent.right
        implicitWidth: 145
        implicitHeight: Design.Theme.controlHeightMedium
        background: null
        model: chartview.chartTypes
        currentIndex: model.indexOf(type)
        onActivated: function(index) {
            var pb = chartview.propertiesBar;
            var reopen = !!pb && variablePlot.plot && pb.currentObject === variablePlot.plot;
            if (pb && chartview.ownsProperties(pb.currentObject))
                pb.reset();
            variablePlot.type = model[index];
            if (variablePlot.plot && model[index] === "Spectrogram") {
                variablePlot.plot.selected = [Sources.first];
            }
            if (variablePlot.plot && reopen) {
                pb.open(variablePlot.plot, opener.propertiesComponent);
            }
        }
    }

    Component { id: rtaProperties; Plot.RTAProperties {} }
    Component { id: magnitudeProperties; Plot.MagnitudeProperties {} }
    Component { id: phaseProperties; Plot.PhaseProperties {} }
    Component { id: groupDelayProperties; Plot.GroupDelayProperties {} }
    Component { id: phaseDelayProperties; Plot.PhaseDelayProperties {} }
    Component { id: impulseProperties; Plot.ImpulseProperties {} }
    Component { id: stepProperties; Plot.StepProperties {} }
    Component { id: coherenceProperties; Plot.CoherenceProperties {} }
    Component { id: spectrogramProperties; Plot.SpectrogramProperties {} }
    Component { id: crestFactorProperties; Plot.CrestFactorProperties {} }
    Component { id: nyquistProperties; Plot.NyquistProperties {} }
    Component { id: levelProperties; Plot.LevelProperties {} }
    Component {
        id: timelineProperties
        Plot.TimelineProperties {
            sources: chartview.sourceList
            fixedSource: chartview.sourceId.toString() !== "{00000000-0000-0000-0000-000000000000}"
        }
    }
    Component {
        id: calculatorProperties
        Loader { sourceComponent: chartview.calculatorComponent }
    }
}
