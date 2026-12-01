import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    color: "#e6000000"
    z: 100

    MouseArea { anchors.fill: parent; onClicked: win.helpVisible = false }

    readonly property var groups: [
        { title: qsTr("Document"), keys: [
            ["Ctrl+N", qsTr("New PDF: blank, from pictures, or combined")],
            ["Ctrl+O", qsTr("Open a PDF")],
            ["Ctrl+P", qsTr("Print")],
            ["Ctrl+S", qsTr("Save")],
            ["Ctrl+Shift+S", qsTr("Save as")],
            ["Ctrl+Z", qsTr("Undo")],
            ["Ctrl+Shift+Z", qsTr("Redo")],
            ["Ctrl+F  /", qsTr("Find text")],
            ["F10", qsTr("The yuzu menu")],
            ["Q", qsTr("Quit")],
            ["?", qsTr("Show or hide these shortcuts")],
            ["U", qsTr("Updates")] ] },
        { title: qsTr("Signing"), keys: [
            ["Space", qsTr("Sign the next empty signature field, or place a new signature")],
            ["S", qsTr("Signature tool: drag out the box where it goes")],
            ["Enter", qsTr("Place the signature in the middle of the page")],
            ["G", qsTr("Signatures panel")] ] },
        { title: qsTr("Actions (the left rail)"), keys: [
            ["V  Esc", qsTr("Select, fill forms; click an object to move, resize, or turn it")],
            ["Tab", qsTr("Next form field")],
            ["H", qsTr("Highlight: click a word or drag over text")],
            ["N", qsTr("Sticky note")],
            ["T", qsTr("Text box")],
            ["D", qsTr("Draw: pen, rectangle, ellipse, line, arrow")],
            ["Del", qsTr("Delete the selected annotation")],
            ["P", qsTr("Pages: thumbnails, rotate, move, insert, delete")],
            ["E", qsTr("Edit: watermark, header & footer, Bates, recognize text, flatten, reduce size, protect")],
            ["F", qsTr("View: find and zoom")] ] },
        { title: qsTr("Pages"), keys: [
            ["J  K", qsTr("Scroll down, up")],
            ["PgDn  PgUp", qsTr("Next, previous page")],
            ["Home  End", qsTr("First, last page")],
            ["+  −  0  9", qsTr("Zoom in, out, fit width, fit page")],
            ["R  Shift+R", qsTr("Rotate the page right, left")],
            ["Alt+↑  Alt+↓", qsTr("Move the page up, down")],
            ["Ctrl+I", qsTr("Insert a PDF after this page")],
            ["Ctrl+B", qsTr("Insert a blank page after this page")],
            ["Ctrl+Del", qsTr("Delete this page")] ] }
    ]

    Flickable {
        anchors.fill: parent
        anchors.margins: 32
        contentHeight: grid.implicitHeight
        clip: true

        GridLayout {
            id: grid
            width: parent.width
            columns: width > 900 ? 2 : 1
            columnSpacing: 48
            rowSpacing: 24

            Repeater {
                model: groups
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: 6
                    Label { text: modelData.title; font.pixelSize: 17; font.weight: Font.DemiBold; color: theme.accent }
                    Repeater {
                        model: modelData.keys
                        delegate: RowLayout {
                            required property var modelData
                            spacing: 16
                            Label {
                                Layout.preferredWidth: 150
                                text: modelData[0]
                                font.family: "monospace"
                                font.pixelSize: 13
                                color: "white"
                            }
                            Label {
                                Layout.fillWidth: true
                                text: modelData[1]
                                wrapMode: Text.Wrap
                                color: "#c8c8d0"
                                font.pixelSize: 13
                            }
                        }
                    }
                }
            }
        }
    }
}
