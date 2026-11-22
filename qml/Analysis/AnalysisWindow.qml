pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import OpenForkMeasure
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Menu as Menu

// A further analysis window: its own charts and properties bar on the shared sources.
// The charts start as a copy of another window's current layout and are not kept.
ApplicationWindow {
    id: window
    objectName: "analysisWindow"
    required property string scope
    property AnalysisViewLayout templateLayout: null
    property alias charts: windowCharts
    signal newAnalysisWindowRequested
    signal windowClosing
    width: 1100
    height: 720
    minimumWidth: 600
    minimumHeight: 480
    visible: false
    title: qsTr("Analysis")
    color: Design.Theme.background
    Material.theme: Design.Theme.dark ? Material.Dark : Material.Light
    Material.background: Design.Theme.background
    Material.foreground: Design.Theme.foreground
    Material.accent: Design.Theme.accent
    Component.onCompleted: {
        if (window.templateLayout)
            windowCharts.viewState.copyFrom(window.templateLayout);
    }
    onClosing: {
        windowClosing();
        Qt.callLater(function() {
            ApplicationSettings.removeTree(window.scope);
            window.destroy();
        });
    }

    SplitView {
        id: split
        anchors.fill: parent
        orientation: Qt.Vertical
        handle: Elements.ResizeHandle {}
        Charts {
            id: windowCharts
            settingsPrefix: window.scope
            propertiesBar: properties
            SplitView.fillHeight: true
            SplitView.minimumHeight: 300
        }
        Elements.PropertiesBar {
            id: properties
            SplitView.minimumHeight: collapsed ? collapsedHeight : 140
            SplitView.preferredHeight: 180
            SplitView.maximumHeight: collapsed ? collapsedHeight : Math.max(180, split.height * 0.55)
        }
    }
    // Secondary windows have no menu bar, so the commands that act on this window are bound here.
    Menu.ActionShortcut {
        actionId: "analysis.newWindow"
        onActivated: window.newAnalysisWindowRequested()
    }
    Menu.ActionShortcut {
        actionId: "analysis.layout1"
        onActivated: windowCharts.quickLayout(1)
    }
    Menu.ActionShortcut {
        actionId: "analysis.layout2"
        onActivated: windowCharts.quickLayout(2)
    }
    Menu.ActionShortcut {
        actionId: "analysis.layout3"
        onActivated: windowCharts.quickLayout(3)
    }
    Menu.ActionShortcut {
        actionId: "analysis.equalHeights"
        onActivated: windowCharts.autoHeight()
    }
    Menu.ActionShortcut {
        actionId: "view.toggleAppearance"
        onActivated: ApplicationAppearance.darkMode = !ApplicationAppearance.darkMode
    }
    Menu.ActionShortcut {
        actionId: "view.fullScreen"
        enabled: Qt.platform.os !== "ios" && Qt.platform.os !== "android"
        onActivated: window.visibility === Window.FullScreen ? window.showNormal() : window.showFullScreen()
    }
}
