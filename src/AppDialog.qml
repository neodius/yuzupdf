import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A Dialog with a plain background: Material's own draws through a shader
// effect, which leaves it invisible on software rendering, and its corners
// should follow the window rounding anyway.
Dialog {
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    Material.roundedScale: theme.radius
    background: Rectangle {
        color: parent ? parent.Material.dialogColor : "#2b2b30"
        radius: theme.radius
    }
    Overlay.modal: Rectangle { color: "#99000000" }
}
