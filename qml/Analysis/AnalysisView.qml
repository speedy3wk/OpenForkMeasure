pragma ComponentBehavior: Bound

import QtQuick
import OpenForkMeasure.Design as Design
import QtQuick.Controls.Basic
import QtQuick.Templates as Templates
import OpenForkMeasure.Elements as Elements

// The analysis view: charts, source sidebar, and properties bar.
// Used as the main-window panel (all panels visible) and as the content of
// secondary analysis windows (sidebar hidden; propertiesBar optionally hidden).
Item {
    id: analysisView

    // Set to false in secondary windows that have no sidebar.
    property bool showSidebar: true
    // Set to false if the host provides its own properties panel.
    property bool showPropertiesBar: true
    // Settings scope of the charts; a secondary window keeps its own layout.
    property string settingsPrefix: "analysis"

    // Aliases so callers can refer to the view's children without knowing the
    // internal ids (mirrors the MeasurementsView pattern).
    readonly property alias charts: innerCharts
    readonly property alias propertiesBar: innerPropertiesBar
    readonly property alias sidebar: innerSidebar

    // The sidebar needs these references from the host window; they are passed
    // in because the sidebar and dialog live at different levels of the tree.
    required property Templates.Drawer navigationMenu
    required property Templates.Popup aboutPopup
    required property Templates.Dialog confirmDialog
    required property bool analysisActive

    // Persistence: the host reads the sizes from settings and passes them in as
    // the preferred sizes; it saves what the user dragged through its own timers.
    // The sizes are reported back only while the user drags, so a window resize
    // that clamps a panel never overwrites the stored layout.
    property int sidebarPreferredWidth: 220
    property bool sidebarCollapsed: false
    property int propertiesPreferredHeight: 180
    property bool propertiesCollapsed: false
    // The size the user last dragged to; the host persists these.
    property int sidebarWidth: sidebarPreferredWidth
    property int propertiesHeight: propertiesPreferredHeight

    Design.SplitView {
        anchors.fill: parent
        orientation: Qt.Horizontal
        handle: Elements.ResizeHandle { vertical: true }

        Design.SplitView {
            id: workspaceSplit
            orientation: Qt.Vertical
            SplitView.fillWidth: true
            SplitView.minimumWidth: 480
            handle: Elements.ResizeHandle {}

            ChartsSetup {
                id: innerCharts
                settingsPrefix: analysisView.settingsPrefix
                propertiesBar: innerPropertiesBar
                SplitView.fillHeight: true
                SplitView.minimumHeight: 300
            }

            Elements.PropertiesBar {
                id: innerPropertiesBar
                visible: analysisView.showPropertiesBar
                SplitView.minimumHeight: collapsed ? collapsedHeight : 140
                SplitView.preferredHeight: analysisView.propertiesPreferredHeight
                SplitView.maximumHeight: collapsed ? collapsedHeight : Math.max(180, workspaceSplit.height * 0.55)
                onHeightChanged: if (!collapsed && height > 0) analysisView.propertiesHeight = Math.round(height)
                onCollapsedChanged: analysisView.propertiesCollapsed = collapsed
                Component.onCompleted: collapsed = analysisView.propertiesCollapsed
            }
        }

        SideBar {
            id: innerSidebar
            objectName: "analysisSidebar"
            visible: analysisView.showSidebar
            propertiesBar: innerPropertiesBar
            analysisCharts: innerCharts
            navigationMenu: analysisView.navigationMenu
            aboutPopup: analysisView.aboutPopup
            confirmDialog: analysisView.confirmDialog
            analysisActive: analysisView.analysisActive
            SplitView.minimumWidth: collapsed ? collapsedWidth : 200
            SplitView.preferredWidth: analysisView.sidebarPreferredWidth
            SplitView.maximumWidth: collapsed ? collapsedWidth : Math.min(440, analysisView.width * 0.45)
            onWidthChanged: if (visible && width > 0 && !collapsed) analysisView.sidebarWidth = Math.round(width)
            onCollapsedChanged: analysisView.sidebarCollapsed = collapsed
            Component.onCompleted: collapsed = analysisView.sidebarCollapsed
        }
    }

    // The collapse toggles live inside the panels and write their own state, so
    // the view mirrors it in both directions instead of binding it.
    onSidebarCollapsedChanged: if (innerSidebar.collapsed !== sidebarCollapsed) innerSidebar.collapsed = sidebarCollapsed
    onPropertiesCollapsedChanged: if (innerPropertiesBar.collapsed !== propertiesCollapsed) innerPropertiesBar.collapsed = propertiesCollapsed
}
