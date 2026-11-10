import QtQuick
import QtQuick.Layouts

// Label with secondary value on the left and optional controls on the right.
RowLayout {
    id: row
    property string label: ""
    property string value: ""
    property string valueObjectName: ""
    default property alias trailing: rowActions.data
    Layout.fillWidth: true
    Layout.topMargin: 6
    Layout.bottomMargin: 6
    spacing: 12
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: row.label
            wrapMode: Text.WordWrap
        }
        Label {
            objectName: row.valueObjectName
            Layout.fillWidth: true
            visible: text.length > 0
            text: row.value
            color: Theme.secondary
            wrapMode: Text.WordWrap
        }
    }
    RowLayout { id: rowActions; spacing: 8 }
}
