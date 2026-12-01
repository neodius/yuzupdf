import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The yuzu (the app's menu), the file, the options of the current action,
// and where you are in the document.
Rectangle {
    id: bar
    implicitHeight: 48
    color: "#151518"

    readonly property bool compact: width < 980
    readonly property bool tight: width < 720

    function focusSearch() { options.focusSearch() }
    function openMenu() { menu.popup(menuButton, 0, menuButton.height) }

    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#26262b" }

    RowLayout {
        anchors.fill: parent
        anchors.rightMargin: 12
        spacing: 6

        // The yuzu: the app's menu.
        ToolButton {
            id: menuButton
            Layout.preferredWidth: 48
            Layout.fillHeight: true
            onClicked: bar.openMenu()
            background: Rectangle { color: menuButton.hovered || menu.visible ? "#202026" : "transparent" }
            contentItem: Item {
                Image {
                    anchors.centerIn: parent
                    source: "qrc:/icons/yuzu.svg"
                    sourceSize: Qt.size(30, 30)
                    width: 30
                    height: 30
                }
                Rectangle {
                    visible: updater.updateAvailable || updater.restartNeeded
                    width: 8; height: 8; radius: 4
                    color: theme.accent
                    border.color: "#151518"
                    border.width: 1.5
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.rightMargin: 6
                    anchors.topMargin: 8
                }
            }
            ToolTip.visible: hovered && !menu.visible
            ToolTip.delay: 500
            ToolTip.text: qsTr("Menu (F10)")
        }

        AppMenu {
            id: menu
            YuzuMenuItem { text: qsTr("Back"); shortcut: "Ctrl+Z"; enabled: backend.canUndo; onTriggered: backend.undo() }
            YuzuMenuItem { text: qsTr("Forward"); shortcut: "Ctrl+Shift+Z"; enabled: backend.canRedo; onTriggered: backend.redo() }
            MenuSeparator {}
            YuzuMenuItem { text: qsTr("New…"); shortcut: "Ctrl+N"; onTriggered: newDialog.open() }
            YuzuMenuItem { text: qsTr("Open…"); shortcut: "Ctrl+O"; onTriggered: win.guarded(backend.chooseFile) }
            YuzuMenuItem { text: qsTr("Combine PDFs…"); onTriggered: win.guarded(backend.chooseCombine) }
            YuzuMenuItem { text: qsTr("Save"); shortcut: "Ctrl+S"; enabled: backend.loaded; onTriggered: backend.save() }
            YuzuMenuItem { text: qsTr("Save As…"); shortcut: "Ctrl+Shift+S"; enabled: backend.loaded; onTriggered: backend.saveAs() }
            YuzuMenuItem { text: qsTr("Print…"); shortcut: "Ctrl+P"; enabled: backend.loaded; onTriggered: printDialog.open() }
            MenuSeparator {}
            YuzuMenuItem { text: qsTr("Export text…"); enabled: backend.loaded && !win.dynamicXfa; onTriggered: backend.chooseExportText() }
            YuzuMenuItem { text: qsTr("Export pages as pictures…"); enabled: backend.loaded && !win.dynamicXfa; onTriggered: backend.chooseExportImages(150) }
            YuzuMenuItem { text: backend.encrypted ? qsTr("Remove password") : qsTr("Protect with password…"); enabled: backend.loaded && !win.dynamicXfa
                onTriggered: backend.encrypted ? backend.unprotect() : protectDialog.open() }
            YuzuMenuItem { text: qsTr("Properties…"); enabled: backend.loaded; onTriggered: propertiesDialog.open() }
            MenuSeparator {}
            YuzuMenuItem {
                text: updater.restartNeeded ? qsTr("Update… (restart to finish)")
                      : updater.updateAvailable ? qsTr("Update… (available)") : qsTr("Update…")
                shortcut: "U"
                onTriggered: updateDialog.open()
            }
            YuzuMenuItem { text: qsTr("Keyboard shortcuts"); shortcut: "?"; onTriggered: win.helpVisible = true }
            YuzuMenuItem { text: qsTr("About YuzuPDF"); onTriggered: aboutDialog.open() }
            MenuSeparator {}
            YuzuMenuItem { text: qsTr("Exit"); shortcut: "Q"; onTriggered: win.requestQuit() }
        }

        Label {
            visible: !bar.tight && backend.loaded
            Layout.maximumWidth: bar.compact ? 140 : 240
            elide: Text.ElideMiddle
            text: backend.fileName
            font.pixelSize: 14
            font.weight: Font.DemiBold
        }
        Rectangle {
            visible: backend.dirty
            width: 7; height: 7; radius: 3.5
            color: theme.accent
            ToolTip.visible: dirtyHover.hovered
            ToolTip.text: qsTr("Unsaved changes")
            HoverHandler { id: dirtyHover }
        }

        Rectangle { visible: backend.loaded; Layout.preferredWidth: 1; Layout.preferredHeight: 24; Layout.leftMargin: 6; color: "#2e2e34" }

        OptionsBar {
            id: options
            visible: backend.loaded
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
        Item { visible: !backend.loaded; Layout.fillWidth: true }

        Label {
            visible: backend.loaded
            color: "#9a9aa2"
            font.pixelSize: 13
            text: bar.compact ? qsTr("%1/%2").arg(win.currentPage + 1).arg(backend.pageCount)
                              : qsTr("Page %1 of %2").arg(win.currentPage + 1).arg(backend.pageCount)
        }
        Label {
            visible: !bar.compact && backend.loaded
            color: "#9a9aa2"
            font.pixelSize: 13
            Layout.leftMargin: 6
            text: Math.round(win.zoom * 100).toLocaleString(Qt.locale(), 'f', 0) + "%"
            property string lang: translator.language
        }
        Button {
            visible: backend.dirty
            text: qsTr("Save")
            highlighted: true
            onClicked: backend.save()
            ToolTip.visible: hovered
            ToolTip.delay: 500
            ToolTip.text: qsTr("Save (Ctrl+S)")
        }
    }
}
