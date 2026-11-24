pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import OpenForkMeasure
import OpenForkMeasure.Analysis as Analysis
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Menu as Menu

// A further analysis window: its own charts and properties bar on the shared sources.
// The charts start as a copy of another window's current layout and are not kept.
ApplicationWindow {
    id: window
    objectName: "analysisWindow"
    required property string scope
    property ViewLayout templateLayout: null
    property alias charts: analysisView.charts
    property alias propertiesBar: analysisView.propertiesBar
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
            analysisView.charts.viewState.copyFrom(window.templateLayout);
    }
    onClosing: {
        windowClosing();
        Qt.callLater(function() {
            ApplicationSettings.removeTree(window.scope);
            window.destroy();
        });
    }

    Analysis.AnalysisView {
        id: analysisView
        anchors.fill: parent
        showSidebar: false       // secondary windows have no sidebar
        showPropertiesBar: true
        settingsPrefix: window.scope
        navigationMenu: null
        aboutPopup: null
        confirmDialog: null
        analysisActive: true
    }
    // Secondary windows have no menu bar, so the commands that act on this window are bound here.
    Menu.ActionShortcut {
        actionId: "analysis.newWindow"
        onActivated: window.newAnalysisWindowRequested()
    }
    Menu.ActionShortcut {
        actionId: "analysis.layout1"
        onActivated: analysisView.charts.quickLayout(1)
    }
    Menu.ActionShortcut {
        actionId: "analysis.layout2"
        onActivated: analysisView.charts.quickLayout(2)
    }
    Menu.ActionShortcut {
        actionId: "analysis.layout3"
        onActivated: analysisView.charts.quickLayout(3)
    }
    Menu.ActionShortcut {
        actionId: "analysis.equalHeights"
        onActivated: analysisView.charts.autoHeight()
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
