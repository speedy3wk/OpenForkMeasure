import QtQuick
import QtQuick.Layouts

// Dialog footer: right-aligned actions in one row that stack vertically when the row does not fit.
GridLayout {
    id: bar

    property real availableWidth: width
    readonly property real requiredWidth: {
        let total = 0;
        let count = 0;
        for (let i = 0; i < children.length; ++i) {
            if (children[i].visible) {
                total += children[i].implicitWidth;
                ++count;
            }
        }
        return total + Math.max(0, count - 1) * columnSpacing;
    }
    readonly property bool stacked: requiredWidth > availableWidth

    columns: stacked ? 1 : children.length
    columnSpacing: Theme.spacingMedium
    rowSpacing: Theme.spacingMedium
}
