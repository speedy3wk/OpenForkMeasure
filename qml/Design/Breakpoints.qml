pragma Singleton
import QtQuick

QtObject {
    readonly property int compactMax: 640
    readonly property int mediumMax: 1000
    readonly property int autoShotColumns: 560
    readonly property int measurementSidebar: 170
    readonly property int measurementSidebarRoom: 360
    readonly property int jobLayout: 720
    readonly property int inlineTabs: 700
    readonly property int locationCapture: 380
    readonly property int locationOffsets: 360
    readonly property int calibrationResult: 440
    readonly property int timelineLegend: 60
    readonly property int analysisWorkspace: 480
    readonly property int propertiesMinimum: 140
    readonly property int sidebarMinimum: 200

    function tier(width: real): int {
        return width < compactMax ? 0 : width < mediumMax ? 1 : 2;
    }
}
