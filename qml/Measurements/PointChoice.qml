pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

// Chooses the measurement point that Live, Events and History show. Every entry
// carries its status, so a point that exceeds its limit is visible while another
// one is shown.
Design.ComboBox {
    id: choice

    // Entries of {id, name, statusText, color}; the status text is empty without an assessment.
    property var points: []
    property string selectedId: ""

    signal chosen(string id)

    model: points
    textRole: "name"
    currentIndex: points.findIndex(function (point: var): bool {
        return point.id === choice.selectedId;
    })
    implicitWidth: 240
    Accessible.name: qsTr("Measurement point")

    contentItem: RowLayout {
        spacing: 8

        Rectangle {
            Layout.leftMargin: 4
            implicitWidth: 8
            implicitHeight: 8
            radius: Design.Theme.radiusSmall
            color: choice.currentIndex >= 0 ? choice.points[choice.currentIndex].color : Design.Theme.secondary
        }

        Design.Label {
            Layout.fillWidth: true
            text: choice.displayText
            elide: Text.ElideRight
        }
    }
    delegate: Basic.ItemDelegate {
        id: option

        required property int index
        required property var modelData

        objectName: "comboBoxOption-" + index
        width: choice.popup.availableWidth
        implicitHeight: 41
        leftPadding: 12
        rightPadding: 12
        text: String(modelData.name)
        font.pointSize: Design.Theme.fontSizeHeading
        highlighted: choice.highlightedIndex === index

        background: Rectangle {
            radius: Design.Theme.radiusSmall
            color: option.highlighted ? Design.Theme.selection : option.hovered ? Design.Theme.surface : "transparent"
        }
        contentItem: RowLayout {
            spacing: 8

            Rectangle {
                implicitWidth: 8
                implicitHeight: 8
                radius: Design.Theme.radiusSmall
                color: option.modelData.color
            }

            Design.Label {
                Layout.fillWidth: true
                text: option.text
                elide: Text.ElideRight
            }

            Design.Label {
                text: String(option.modelData.statusText)
                color: Design.Theme.secondary
                font.pointSize: Design.Theme.fontSizeBody
            }
        }
    }

    onActivated: function (index: int): void {
        choice.chosen(String(choice.points[index].id));
    }
}
