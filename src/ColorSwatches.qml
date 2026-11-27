import QtQuick
import QtQuick.Controls

// A row of colors to pick from; `current` is "#rrggbb".
Row {
    id: swatches
    property var colors: []
    property string current
    signal picked(string color)
    spacing: 6

    Repeater {
        model: swatches.colors
        delegate: Rectangle {
            required property var modelData
            readonly property bool chosen: modelData.toLowerCase() === swatches.current.toLowerCase()
            width: 22; height: 22
            radius: 11
            color: modelData
            border.width: chosen ? 2 : 1
            border.color: chosen ? "white" : "#3a3a42"
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            Rectangle {
                visible: parent.chosen
                anchors.centerIn: parent
                width: 26; height: 26; radius: 13
                color: "transparent"
                border.width: 2
                border.color: theme.accent
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: swatches.picked(modelData)
            }
        }
    }
}
