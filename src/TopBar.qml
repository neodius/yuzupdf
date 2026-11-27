import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: bar
    implicitHeight: 48
    color: "#151518"

    // Tiled next to other windows the bar gets narrow; drop the extras
    // before anything important is pushed off the edge.
    readonly property bool compact: width < 980
    readonly property bool tight: width < 720

    function focusSearch() { searchField.forceActiveFocus(); searchField.selectAll() }

    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#26262b" }

    component ToolChip: Button {
        id: chip
        property string tool
        property string key
        flat: true
        checkable: false
        highlighted: win.tool === tool
        text: label
        property string label
        font.pixelSize: bar.tight ? 12 : 13
        Material.roundedScale: theme.radius
        leftPadding: bar.compact ? 6 : 10
        rightPadding: bar.compact ? 6 : 10
        onClicked: win.setTool(tool)
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: qsTr("%1 (%2)").arg(label).arg(key)
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 4

        Label {
            visible: !bar.tight
            Layout.maximumWidth: bar.compact ? 140 : 260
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

        Item { Layout.preferredWidth: bar.compact ? 4 : 16 }

        ToolChip { tool: "select"; key: "V"; label: qsTr("Select") }
        // Dynamic XFA pages are redrawn from the form, so annotations
        // wouldn't stay on them.
        ToolChip { tool: "highlight"; key: "H"; label: qsTr("Highlight"); visible: !win.dynamicXfa }
        ToolChip { tool: "note"; key: "N"; label: qsTr("Note"); visible: !win.dynamicXfa }
        ToolChip { tool: "draw"; key: "D"; label: qsTr("Draw"); visible: !win.dynamicXfa }
        ToolChip { tool: "text"; key: "T"; label: qsTr("Text"); visible: !win.dynamicXfa }
        ToolChip { tool: "sign"; key: "S"; label: qsTr("Sign") }

        Item { Layout.fillWidth: true }

        TextField {
            id: searchField
            visible: win.searchVisible
            Layout.preferredWidth: bar.compact ? 140 : 220
            Layout.preferredHeight: 36
            topPadding: 0
            bottomPadding: 0
            placeholderText: qsTr("Find")
            font.pixelSize: 13
            onTextEdited: win.runSearch(text)
            Keys.onReturnPressed: function (event) { win.stepSearch(event.modifiers & Qt.ShiftModifier ? -1 : 1) }
            Keys.onEnterPressed: function (event) { win.stepSearch(event.modifiers & Qt.ShiftModifier ? -1 : 1) }
            Keys.onEscapePressed: { win.searchVisible = false; win.searchHits = []; text = ""; view.forceActiveFocus() }
        }
        Label {
            visible: win.searchVisible && searchField.text.length > 0
            color: "#9a9aa2"
            font.pixelSize: 12
            text: win.searchHits.length === 0 ? qsTr("No matches")
                                              : qsTr("%1 of %2").arg(win.searchIndex + 1).arg(win.searchHits.length)
        }

        Item { Layout.preferredWidth: 8 }

        Label {
            color: "#9a9aa2"
            font.pixelSize: 13
            text: bar.compact ? qsTr("%1/%2").arg(win.currentPage + 1).arg(backend.pageCount)
                              : qsTr("Page %1 of %2").arg(win.currentPage + 1).arg(backend.pageCount)
        }
        Label {
            visible: !bar.compact
            color: "#9a9aa2"
            font.pixelSize: 13
            Layout.leftMargin: 8
            text: Math.round(win.zoom * 100).toLocaleString(Qt.locale(), 'f', 0) + "%"
            property string lang: translator.language
        }

        Item { Layout.preferredWidth: 8 }

        Button {
            flat: true
            text: qsTr("Signatures")
            highlighted: win.signaturesVisible
            visible: backend.signatures.length > 0 && !bar.compact
            onClicked: win.signaturesVisible = !win.signaturesVisible
            ToolTip.visible: hovered
            ToolTip.delay: 500
            ToolTip.text: qsTr("Signatures panel (G)")
        }
        Button {
            id: updateButton
            flat: true
            text: qsTr("Update")
            visible: !bar.tight
            onClicked: updateDialog.open()
            ToolTip.visible: hovered
            ToolTip.delay: 500
            ToolTip.text: updater.updateAvailable ? qsTr("Updates are available (U)") : qsTr("Check for updates (U)")
            Rectangle {
                visible: updater.updateAvailable
                width: 8; height: 8; radius: 4
                color: theme.accent
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.topMargin: 8
                anchors.rightMargin: 6
            }
        }
        Button {
            text: qsTr("Save")
            enabled: backend.dirty
            highlighted: backend.dirty
            onClicked: backend.save()
            ToolTip.visible: hovered
            ToolTip.delay: 500
            ToolTip.text: qsTr("Save (Ctrl+S)")
        }
    }
}
