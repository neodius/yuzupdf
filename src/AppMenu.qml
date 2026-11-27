import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A Menu with a plain background, for the same reason as AppDialog.
Menu {
    Material.roundedScale: theme.radius
    background: Rectangle {
        implicitWidth: 220
        color: parent ? parent.Material.dialogColor : "#2b2b30"
        radius: Math.min(4, theme.radius)
        border.color: "#34343c"
    }
}
