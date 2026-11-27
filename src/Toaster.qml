import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// One message at a time at the bottom of the window. Errors stay longer and
// can be clicked away.
Item {
    id: toaster
    anchors.fill: parent
    z: 50

    property string message: ""
    property bool isError: false

    function show(text, error) {
        message = text
        isError = !!error
        hideTimer.interval = error ? 9000 : 4500
        hideTimer.restart()
    }

    Timer { id: hideTimer; onTriggered: toaster.message = "" }

    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        width: Math.min(text.implicitWidth + 32, parent.width - 32)
        height: text.implicitHeight + 20
        radius: Math.min(8, theme.radius)
        color: toaster.isError ? "#4a1c1c" : "#26262c"
        border.color: toaster.isError ? "#ef5350" : "#3a3a42"
        opacity: toaster.message.length > 0 ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Label {
            id: text
            anchors.centerIn: parent
            width: Math.min(implicitWidth, toaster.width - 64)
            wrapMode: Text.Wrap
            text: toaster.message
            color: "white"
        }
        MouseArea { anchors.fill: parent; onClicked: toaster.message = "" }
    }
}
