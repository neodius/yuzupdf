import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Window

// Page thumbnails; right-click one for page operations.
Rectangle {
    color: "#151518"

    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: "#26262b" }

    ListView {
        id: thumbs
        anchors.fill: parent
        anchors.margins: 12
        clip: true
        spacing: 12
        model: backend.loaded ? backend.pageCount : 0
        currentIndex: win.currentPage
        onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

        delegate: Item {
            id: thumb
            required property int index
            readonly property size points: backend.generation >= 0 ? backend.pageSize(index) : Qt.size(612, 792)
            readonly property real imageWidth: thumbs.width - 16
            width: thumbs.width
            height: imageWidth * points.height / Math.max(1, points.width) + 24

            Rectangle {
                id: frame
                x: 8
                width: thumb.imageWidth
                height: thumb.height - 24
                color: "white"
                border.width: thumb.index === win.currentPage ? 2 : 0
                border.color: theme.accent
                Image {
                    anchors.fill: parent
                    anchors.margins: frame.border.width
                    asynchronous: !win.dynamicXfa
                    cache: false
                    retainWhileLoading: true
                    source: win.dynamicXfa
                            // Thumbnails follow saved versions, not every caret blink.
                            ? "image://xfa/%1/%2/%3".arg(backend.generation).arg(thumb.index)
                              .arg(Math.round(thumb.imageWidth * Screen.devicePixelRatio))
                            : "image://page/%1/%2/%3".arg(backend.generation).arg(thumb.index)
                              .arg(Math.round(thumb.imageWidth * Screen.devicePixelRatio))
                }
            }
            Label {
                anchors.top: frame.bottom
                anchors.topMargin: 4
                anchors.horizontalCenter: frame.horizontalCenter
                text: (thumb.index + 1).toLocaleString(Qt.locale(), 'f', 0)
                property string lang: translator.language
                color: thumb.index === win.currentPage ? theme.accent : "#9a9aa2"
                font.pixelSize: 12
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: function (mouse) {
                    view.showPage(thumb.index)
                    if (mouse.button === Qt.RightButton && !win.dynamicXfa) {
                        pageMenu.page = thumb.index
                        pageMenu.popup()
                    }
                }
            }
        }
    }

    AppMenu {
        id: pageMenu
        property int page: 0
        MenuItem { text: qsTr("Rotate right (R)"); onTriggered: backend.rotatePage(pageMenu.page, 90) }
        MenuItem { text: qsTr("Rotate left (Shift+R)"); onTriggered: backend.rotatePage(pageMenu.page, -90) }
        MenuSeparator {}
        MenuItem { text: qsTr("Move up (Alt+Up)"); enabled: pageMenu.page > 0; onTriggered: backend.movePage(pageMenu.page, pageMenu.page - 1) }
        MenuItem { text: qsTr("Move down (Alt+Down)"); enabled: pageMenu.page < backend.pageCount - 1; onTriggered: backend.movePage(pageMenu.page, pageMenu.page + 1) }
        MenuItem { text: qsTr("Insert PDF after… (Ctrl+I)"); onTriggered: backend.chooseInsert(pageMenu.page) }
        MenuItem { text: qsTr("Insert blank page after (Ctrl+B)"); onTriggered: backend.insertBlankPage(pageMenu.page) }
        MenuItem { text: qsTr("Duplicate"); onTriggered: backend.duplicatePage(pageMenu.page) }
        MenuItem { text: qsTr("Extract…"); onTriggered: { view.showPage(pageMenu.page); pagesDialog.openFor("extract") } }
        MenuSeparator {}
        MenuItem { text: qsTr("Delete page (Ctrl+Del)"); enabled: backend.pageCount > 1; onTriggered: backend.deletePage(pageMenu.page) }
    }
}
