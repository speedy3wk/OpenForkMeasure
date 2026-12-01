pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

// Shared sheet body: title and content scroll together, the action bar stays fixed at the bottom.
ColumnLayout {
    id: layout

    property string title: ""
    property string subtitle: ""
    property real baseFontSize: Theme.fontSizeBodyLarge
    default property alias content: body.data
    property alias actions: actionRow.data
    property alias scrollObjectName: scroll.objectName

    function scrollToTop(): void {
        (scroll.contentItem as Flickable).contentY = 0;
    }

    spacing: 0

    ScrollView {
        id: scroll

        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: contentHeight
        contentWidth: availableWidth
        contentHeight: body.implicitHeight + 40
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: body

            x: 20
            y: 20
            width: scroll.availableWidth - 40
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                // Wide controls can widen the body column; keep the header readable within the visible sheet.
                Layout.maximumWidth: body.width
                Layout.bottomMargin: -4
                spacing: 4

                Design.Label {
                    Layout.fillWidth: true
                    text: layout.title
                    font.pointSize: Math.max(Theme.fontSizeTitle, layout.baseFontSize * 1.15)
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    Accessible.role: Accessible.Heading
                }

                Design.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: layout.subtitle
                    color: Design.Theme.secondary
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    Design.Divider {
    }

    Design.ActionBar {
        id: actionRow

        Layout.alignment: Qt.AlignRight
        Layout.margins: 16
        availableWidth: layout.width - 32
    }
}
