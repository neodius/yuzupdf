import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A labelled command in the options bar.
ToolButton {
    id: option
    property string iconPath
    property string label
    property string key
    property bool active: false

    implicitHeight: 36
    Material.roundedScale: theme.radius
    leftPadding: 8
    rightPadding: 10
    contentItem: RowLayout {
        spacing: 6
        Icon {
            visible: option.iconPath.length > 0
            path: option.iconPath
            size: 18
            color: !option.enabled ? "#55555c" : option.active ? theme.accent : "#d8d8de"
        }
        Label {
            visible: text.length > 0
            text: option.label
            font.pixelSize: 13
            color: !option.enabled ? "#55555c" : option.active ? theme.accent : "#d8d8de"
        }
    }
    background: Rectangle {
        radius: Math.min(6, theme.radius)
        color: option.active ? Qt.alpha(theme.accent, 0.14) : option.hovered && option.enabled ? "#24242a" : "transparent"
    }
    ToolTip.visible: hovered && key.length > 0
    ToolTip.delay: 500
    ToolTip.text: qsTr("%1 (%2)").arg(label).arg(key)
}
