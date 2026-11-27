import QtQuick
import QtQuick.Shapes

// A line icon drawn from SVG path data on a 24-unit grid, in any color, so
// it follows the theme. The paths live in Icons.js.
Item {
    id: icon
    property string path
    property color color: "white"
    property real size: 20
    property real lineWidth: 1.8
    implicitWidth: size
    implicitHeight: size

    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: icon.size / 24
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: icon.color
            strokeWidth: icon.lineWidth
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: icon.path }
        }
    }
}
