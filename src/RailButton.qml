import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One action on the left rail: an icon, and its name when the rail is
// expanded. Selected while its options are showing along the top.
ItemDelegate {
    id: button
    property string iconPath
    property string label
    property string key
    property bool expanded: false
    property bool selected: false

    implicitHeight: 44
    leftPadding: 0
    rightPadding: 8
    Material.roundedScale: theme.radius
    highlighted: selected

    contentItem: RowLayout {
        spacing: 10
        Item {
            Layout.preferredWidth: 48
            Layout.fillHeight: true
            Icon {
                anchors.centerIn: parent
                path: button.iconPath
                size: 20
                color: button.selected ? theme.accent : (button.hovered ? "white" : "#b8b8c0")
            }
        }
        Label {
            visible: button.expanded
            Layout.fillWidth: true
            text: button.label
            elide: Text.ElideRight
            color: button.selected ? theme.accent : "#d8d8de"
            font.pixelSize: 13
        }
        Label {
            visible: button.expanded && button.key.length > 0
            text: button.key
            color: "#6a6a72"
            font.pixelSize: 11
            font.family: "monospace"
        }
    }

    background: Rectangle {
        color: button.selected ? Qt.alpha(theme.accent, 0.14) : button.hovered ? "#202026" : "transparent"
        radius: Math.min(6, theme.radius)
        Rectangle {
            visible: button.selected
            width: 3
            height: parent.height - 14
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            radius: 1.5
            color: theme.accent
        }
    }

    ToolTip.visible: hovered && !expanded
    ToolTip.delay: 400
    ToolTip.text: key.length > 0 ? qsTr("%1 (%2)").arg(label).arg(key) : label
}
