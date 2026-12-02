pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

// Label with secondary value on the left and optional controls on the right.
// Controls move below the text when the row is too narrow to show them in full.
GridLayout {
    id: row

    property string label: ""
    property string value: ""
    property string valueObjectName: ""
    property color valueColor: Theme.secondary
    default property alias trailing: rowActions.data
    readonly property bool stacked: width > 0 && rowActions.implicitWidth > 0 && width < rowActions.implicitWidth + columnSpacing + 160

    Layout.fillWidth: true
    Layout.topMargin: 6
    Layout.bottomMargin: 6
    columns: stacked ? 1 : 2
    columnSpacing: Theme.spacingLarge
    rowSpacing: Theme.spacingMedium

    ColumnLayout {
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        spacing: Theme.spacingTiny

        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: row.label
            wrapMode: Text.Wrap
        }

        Label {
            objectName: row.valueObjectName
            Layout.fillWidth: true
            visible: text.length > 0
            text: row.value
            color: row.valueColor
            wrapMode: Text.Wrap
        }
    }

    RowLayout {
        id: rowActions

        Layout.minimumWidth: implicitWidth
        Layout.maximumWidth: implicitWidth
        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
        spacing: Theme.spacingMedium
    }
}
