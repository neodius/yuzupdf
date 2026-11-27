import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A menu entry with its shortcut on the right, grayed out when disabled.
MenuItem {
    id: item
    property string shortcut
    implicitWidth: 240
    contentItem: RowLayout {
        spacing: 16
        Label {
            Layout.fillWidth: true
            text: item.text
            color: item.enabled ? "#e8e8ee" : "#55555c"
            font.pixelSize: 13
        }
        Label {
            text: item.shortcut
            color: item.enabled ? "#7a7a82" : "#45454c"
            font.pixelSize: 12
        }
    }
}
