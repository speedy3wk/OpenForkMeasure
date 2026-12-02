import QtQuick
import QtQuick.Shapes

// Indeterminate progress ring: a full track with a rotating accent arc.
// One shared look for every "working" state, so a background export and a
// timeline load read as the same kind of wait.
Item {
    id: indicator

    // Whether the ring spins. The ring hides itself while stopped; a caller
    // that needs it hidden for another reason can still set `visible`.
    property bool running: false
    // Outer diameter of the ring.
    property real diameter: 20
    // Stroke width of the track and of the moving arc.
    property real lineWidth: 2
    property color color: Theme.accent
    property color trackColor: Color.transparent(Theme.secondary, 0.25)
    // Milliseconds per revolution.
    property int revolution: Theme.durationSpinner
    // Fraction of the circle the moving arc covers.
    property real sweep: 0.3
    // Accessible name; the visible label next to the ring usually carries it.
    property string text: ""
    readonly property real ringRadius: Math.max(0, Math.min(width, height) / 2 - lineWidth / 2)

    implicitWidth: diameter
    implicitHeight: diameter
    visible: running
    Accessible.role: Accessible.ProgressBar
    Accessible.name: text

    NumberAnimation on rotation {
        from: 0
        to: 360
        duration: indicator.revolution
        loops: Animation.Infinite
        running: indicator.running
    }

    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: indicator.trackColor
            strokeWidth: indicator.lineWidth
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap

            PathAngleArc {
                centerX: indicator.width / 2
                centerY: indicator.height / 2
                radiusX: indicator.ringRadius
                radiusY: indicator.ringRadius
                startAngle: 0
                sweepAngle: 360
            }
        }

        ShapePath {
            strokeColor: indicator.color
            strokeWidth: indicator.lineWidth
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap

            PathAngleArc {
                centerX: indicator.width / 2
                centerY: indicator.height / 2
                radiusX: indicator.ringRadius
                radiusY: indicator.ringRadius
                startAngle: 0
                sweepAngle: 360 * indicator.sweep
            }
        }
    }
}
