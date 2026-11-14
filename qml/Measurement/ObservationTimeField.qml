pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

RowLayout {
    id: field
    property string text: ""
    property date selectedDate: new Date()
    property date displayedMonth: new Date(selectedDate.getFullYear(), selectedDate.getMonth(), 1)
    property bool synchronizing: false
    property int milliseconds: 0
    readonly property bool hasValue: text.length > 0
    spacing: 6

    function showMonth(value: var): void {
        displayedMonth = new Date(value.getFullYear(), value.getMonth(), 1);
    }

    function calendarDate(index: int): var {
        const first = new Date(displayedMonth.getFullYear(), displayedMonth.getMonth(), 1);
        const offset = (first.getDay() + 6) % 7;
        return new Date(displayedMonth.getFullYear(), displayedMonth.getMonth(), index - offset + 1);
    }

    function syncFromText(): void {
        const parsed = text ? new Date(text) : new Date();
        if (Number.isNaN(parsed.getTime()))
            return;
        synchronizing = true;
        selectedDate = new Date(parsed.getFullYear(), parsed.getMonth(), parsed.getDate());
        showMonth(selectedDate);
        hour.value = parsed.getHours();
        minute.value = parsed.getMinutes();
        second.value = parsed.getSeconds();
        milliseconds = parsed.getMilliseconds();
        synchronizing = false;
    }

    function commit(): void {
        if (synchronizing)
            return;
        const value = new Date(selectedDate.getFullYear(), selectedDate.getMonth(), selectedDate.getDate(),
                               hour.value, minute.value, second.value, milliseconds);
        text = value.toISOString();
        showMonth(selectedDate);
    }

    onTextChanged: syncFromText()

    Design.Button {
        id: dateButton
        objectName: "observationDateButton"
        Layout.fillWidth: true
        text: field.hasValue ? Qt.formatDate(field.selectedDate, "yyyy-MM-dd") : qsTr("Choose date…")
        Accessible.name: qsTr("Choose observation date")
        Accessible.description: qsTr("Local date and time; saved as UTC.")
        onClicked: datePopup.open()
    }
    Design.SpinBox {
        id: hour
        from: 0
        to: 23
        value: 12
        Accessible.name: qsTr("Hour")
        visible: field.hasValue
        onValueModified: field.commit()
    }
    Design.Label {
        visible: field.hasValue
        text: ":"
        color: Design.Theme.secondary
    }
    Design.SpinBox {
        id: minute
        from: 0
        to: 59
        value: 0
        Accessible.name: qsTr("Minute")
        visible: field.hasValue
        onValueModified: field.commit()
    }
    Design.Label {
        visible: field.hasValue
        text: ":"
        color: Design.Theme.secondary
    }
    Design.SpinBox {
        id: second
        objectName: "observationSecond"
        from: 0
        to: 59
        value: 0
        Accessible.name: qsTr("Second")
        visible: field.hasValue
        onValueModified: {
            field.milliseconds = 0;
            field.commit();
        }
    }

    Item {
        Layout.preferredWidth: 0
        Layout.preferredHeight: 0
        Popup {
            id: datePopup
            parent: Overlay.overlay
            x: (parent.width - width) / 2
            y: (parent.height - height) / 2
            modal: true
            padding: 12
            contentItem: ColumnLayout {
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    Design.ToolButton {
                        text: "\u2039"
                        Accessible.name: qsTr("Previous month")
                        onClicked: field.showMonth(new Date(field.displayedMonth.getFullYear(),
                                                             field.displayedMonth.getMonth() - 1, 1))
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        text: Qt.formatDate(field.displayedMonth, "MMMM yyyy")
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Design.ToolButton {
                        text: "\u203A"
                        Accessible.name: qsTr("Next month")
                        onClicked: field.showMonth(new Date(field.displayedMonth.getFullYear(),
                                                             field.displayedMonth.getMonth() + 1, 1))
                    }
                }
                GridLayout {
                    columns: 7
                    rowSpacing: 4
                    columnSpacing: 4
                    Repeater {
                        model: [qsTr("M"), qsTr("T"), qsTr("W"), qsTr("T"), qsTr("F"), qsTr("S"), qsTr("S")]
                        delegate: Design.Label {
                            required property string modelData
                            Layout.preferredWidth: 36
                            horizontalAlignment: Text.AlignHCenter
                            text: modelData
                            color: Design.Theme.secondary
                        }
                    }
                    Repeater {
                        model: 42
                        delegate: Design.Button {
                            required property int index
                            readonly property date cellDate: field.calendarDate(index)
                            Layout.preferredWidth: 36
                            Layout.preferredHeight: 34
                            text: String(cellDate.getDate())
                            enabled: cellDate.getMonth() === field.displayedMonth.getMonth() &&
                                     cellDate.getFullYear() === field.displayedMonth.getFullYear()
                            highlighted: cellDate.getTime() === field.selectedDate.getTime()
                            Accessible.name: Qt.formatDate(cellDate, "yyyy-MM-dd")
                            onClicked: {
                                field.selectedDate = cellDate;
                                field.commit();
                                datePopup.close();
                            }
                        }
                    }
                }
            }
        }
    }
}
