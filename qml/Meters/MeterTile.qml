/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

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
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

// One numeric readout. The value is the hero of the tile; the supporting
// lines below it carry the Leq context (elapsed time, forecast, verdict) and
// are deliberately readable rather than decorative.
Rectangle {
    id: control
    property string title
    property string titleDetail
    property string value
    property string statusText
    property string previewText
    property string previewVerdict
    property string budget
    property string indication
    property string sourceName
    property real threshold
    // The tile shows a value the active profile assesses.
    property bool profileMatched: false
    border.width: 1
    border.color: Design.Theme.meterBorder
    color: Design.Theme.meterSurface
    clip: true

    readonly property color valueColor:
        control.indication === "red" ? Design.Theme.meterOver :
        control.indication === "yellow" ? Design.Theme.meterWarn :
        control.indication === "unknown" ? Design.Theme.meterUnknown :
        control.indication === "green" ? Design.Theme.meterOk :
        Number(control.value) > control.threshold ?
            Design.Theme.meterOver :
            Design.Theme.meterOk

    // Verdict colour for the forecast line: the same scale as the value, so a
    // "reduce level" warning reads as a warning and not as a caption.
    readonly property color verdictColor:
        control.budget === "exhausted" ? Design.Theme.meterOver :
        control.budget === "reduce" ? Design.Theme.meterWarn :
        control.budget === "safe" ? Design.Theme.meterOk :
        Design.Theme.secondary

    // Caption scale follows the tile so a small tile does not drown in
    // full-size captions and a large tile does not leave them tiny.
    readonly property int captionSize: Math.max(Math.round(Design.Theme.pixelsForPoints(Design.Theme.fontSizeTiny)),
        Math.min(Math.round(Design.Theme.pixelsForPoints(Design.Theme.fontSizeLarge)), Math.round(control.height * 0.11)))

    // Padding shrinks with the tile so a small tile keeps room for its content.
    readonly property int padding: Math.max(Design.Theme.spacingTiny,
        Math.min(Design.Theme.spacingMedium, Math.round(control.height * 0.05)))

    // Header and footer are supporting text, so they sit one step below the
    // context captions.
    readonly property int headerSize: Math.max(Math.round(Design.Theme.pixelsForPoints(Design.Theme.fontSizeTiny)),
        control.captionSize - 1)

    // One caption line including its leading.
    readonly property int lineHeight: Math.ceil(control.captionSize * 1.4)

    // Room a context line needs, including its gap. The visibility thresholds
    // below depend only on the tile height and the caption scale, never on the
    // value size, so the value can fill the remaining space without a cycle.
    readonly property int contextLine: control.lineHeight + Design.Theme.spacingTiny

    // Drop order on short tiles: source, then verdict, then forecast, then
    // elapsed. The value itself is never dropped.
    readonly property bool showStatus: control.statusText.length > 0
        && control.height >= control.padding * 2 + control.lineHeight * 3 + control.contextLine
    readonly property bool showPreview: control.previewText.length > 0
        && control.height >= control.padding * 2 + control.lineHeight * 3 + control.contextLine * 3
    readonly property bool showVerdict: control.previewVerdict.length > 0
        && control.height >= control.padding * 2 + control.lineHeight * 3 + control.contextLine * 4
    // The footer is the cheapest line to keep: it only needs the header, the
    // value and itself, so it stays visible whenever that much room exists.
    readonly property bool showSource: control.sourceName.length > 0
        && control.height >= control.padding * 2 + control.lineHeight * 3

    // Header (title) and footer (source) are pinned to the tile edges with
    // padding; the readout itself is the content in between and is centred.
    ColumnLayout {
        id: meter
        anchors.fill: parent
        anchors.margins: control.padding
        spacing: Design.Theme.spacingTiny

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            spacing: 0

            Design.Label {
                objectName: "numericMeterTitle"
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                text: control.profileMatched ? "● " + control.title : control.title
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                font.pointSize: Design.Theme.pointsForPixels(control.headerSize)
                color: Design.Theme.secondary
            }

            // Detector and window qualifiers, one step down from the title.
            Design.Label {
                objectName: "numericMeterTitleDetail"
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                visible: control.titleDetail.length > 0
                text: control.titleDetail
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                font.pointSize: Design.Theme.pointsForPixels(control.headerSize)
                color: Design.Theme.secondary
                opacity: 0.75
            }
        }

        // Content: value plus the Leq context. The context belongs to the
        // reading, so it sits directly under the value instead of drifting to
        // the footer.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            spacing: Design.Theme.spacingTiny

            Item { Layout.fillHeight: true }

            Design.Label {
                objectName: "numericMeterValue"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                Layout.minimumWidth: 0

                color: control.valueColor
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: control.value

                font.pointSize: Math.max(Design.Theme.fontSizeMeter,
                                         Design.Theme.pointsForPixels(control.height * 0.5))
                font.features: Design.Theme.tabularFigures
                fontSizeMode: Text.Fit
                minimumPointSize: Design.Theme.fontSizeCaption
                clip: true
            }

            // Elapsed / provisional progress: the running context of the value.
            Design.Label {
                id: status
                objectName: "numericMeterStatus"
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                visible: control.showStatus
                text: control.statusText
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                font.pointSize: Design.Theme.pointsForPixels(control.captionSize)
                color: Design.Theme.foreground
            }

            // Forecast figures: the projected end level and the limit.
            Design.Label {
                id: preview
                objectName: "numericMeterPreview"
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                Layout.minimumWidth: 0
                visible: control.showPreview
                text: control.previewText
                horizontalAlignment: Text.AlignHCenter
                font.pointSize: Design.Theme.pointsForPixels(control.captionSize)
                color: Design.Theme.foreground
                wrapMode: Text.WordWrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }

            // Verdict: the actionable part, coloured by the remaining budget.
            Design.Label {
                objectName: "numericMeterVerdict"
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                visible: control.showVerdict
                text: control.previewVerdict
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                font.pointSize: Design.Theme.pointsForPixels(control.captionSize)
                font.weight: Font.DemiBold
                color: control.verdictColor
            }

            Item { Layout.fillHeight: true }
        }

        Design.Label {
            objectName: "numericMeterSource"
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            visible: control.showSource
            text: control.sourceName
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            font.pointSize: Design.Theme.pointsForPixels(control.headerSize)
            color: Design.Theme.secondary
        }
    }
}
