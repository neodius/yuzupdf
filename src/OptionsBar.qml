import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Icons.js" as Icons

// The options of the action picked on the rail, along the top. Scrolls
// sideways when the window is too narrow for them.
Flickable {
    id: bar
    clip: true
    contentWidth: row.implicitWidth
    contentHeight: height
    flickableDirection: Flickable.HorizontalFlick
    boundsBehavior: Flickable.StopAtBounds
    interactive: contentWidth > width

    function focusSearch() { searchField.forceActiveFocus(); searchField.selectAll() }

    component Divider: Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 22; color: "#2e2e34" }
    component Caption: Label { color: "#7a7a82"; font.pixelSize: 12 }

    readonly property bool hasPages: backend.loaded && !win.dynamicXfa
    readonly property bool wide: width > 900

    RowLayout {
        id: row
        height: bar.height
        spacing: 4

        // Select ---------------------------------------------------------
        RowLayout {
            visible: win.section === "select"
            spacing: 4
            Caption { text: win.dynamicXfa ? qsTr("Click a field to fill it")
                            : win.selected ? qsTr("Drag to move, a corner to resize, the dot to turn; Shift keeps the shape")
                            : qsTr("Click a field to fill it, or an object to move, resize, or turn it") }
            Divider {}
            OptionButton { iconPath: Icons.nextField; label: qsTr("Next field"); key: "Tab"; visible: !win.dynamicXfa
                onClicked: { const f = win.focusedField; win.nextField(f ? f.page : -1, f ? f.id : -1, false) } }
            OptionButton { iconPath: Icons.trash; label: qsTr("Delete selected"); key: "Del"; enabled: win.selected !== null
                onClicked: win.deleteSelected() }
            OptionButton { iconPath: Icons.rotateLeft; label: qsTr("Turn left"); enabled: win.selectionTurnable; onClicked: win.turnSelected(-90) }
            OptionButton { iconPath: Icons.rotateRight; label: qsTr("Turn right"); enabled: win.selectionTurnable; onClicked: win.turnSelected(90) }
            OptionButton { iconPath: Icons.clear; label: qsTr("Clear selection"); key: "Esc"; enabled: win.selected !== null; onClicked: win.selected = null }
        }

        // Highlight -----------------------------------------------------
        RowLayout {
            visible: win.section === "highlight"
            spacing: 4
            OptionButton { label: qsTr("Highlight"); active: win.highlightKind === "highlight"; onClicked: win.highlightKind = "highlight" }
            OptionButton { label: qsTr("Underline"); active: win.highlightKind === "underline"; onClicked: win.highlightKind = "underline" }
            OptionButton { label: qsTr("Strikeout"); active: win.highlightKind === "strikeout"; onClicked: win.highlightKind = "strikeout" }
            Divider {}
            ColorSwatches {
                colors: win.highlightKind === "highlight" ? ["#FFE45C", "#A6F28C", "#8CD7FF", "#FFA6D2", "#FFB870"]
                                                         : ["#E5484D", "#1F4FD8", "#2F9E44", "#000000"]
                current: win.highlightKind === "highlight" ? win.highlightColor : win.markColor
                onPicked: function (c) { if (win.highlightKind === "highlight") win.highlightColor = c; else win.markColor = c }
            }
            Divider {}
            Caption { text: qsTr("Click a word or drag over text") }
        }

        // Note ------------------------------------------------------------
        RowLayout {
            visible: win.section === "note"
            spacing: 4
            ColorSwatches {
                colors: ["#FFD60A", "#A6F28C", "#8CD7FF", "#FFA6D2", "#FFB870"]
                current: win.noteColor
                onPicked: function (c) { win.noteColor = c }
            }
            Divider {}
            OptionButton { iconPath: Icons.trash; label: qsTr("Delete selected"); key: "Del"; enabled: win.selected !== null
                onClicked: win.deleteSelected() }
            Divider {}
            Caption { text: qsTr("Click where the note goes") }
        }

        // Draw ------------------------------------------------------------
        RowLayout {
            visible: win.section === "draw"
            spacing: 4
            OptionButton { iconPath: Icons.pen; label: bar.wide ? qsTr("Pen") : ""; active: win.drawShape === "pen"; onClicked: win.drawShape = "pen"
                ToolTip.visible: hovered; ToolTip.text: qsTr("Pen") }
            OptionButton { iconPath: Icons.rectangle; label: bar.wide ? qsTr("Rectangle") : ""; active: win.drawShape === "rectangle"; onClicked: win.drawShape = "rectangle"
                ToolTip.visible: hovered; ToolTip.text: qsTr("Rectangle") }
            OptionButton { iconPath: Icons.ellipse; label: bar.wide ? qsTr("Ellipse") : ""; active: win.drawShape === "ellipse"; onClicked: win.drawShape = "ellipse"
                ToolTip.visible: hovered; ToolTip.text: qsTr("Ellipse") }
            OptionButton { iconPath: Icons.line; label: bar.wide ? qsTr("Line") : ""; active: win.drawShape === "line"; onClicked: win.drawShape = "line"
                ToolTip.visible: hovered; ToolTip.text: qsTr("Line") }
            OptionButton { iconPath: Icons.arrow; label: bar.wide ? qsTr("Arrow") : ""; active: win.drawShape === "arrow"; onClicked: win.drawShape = "arrow"
                ToolTip.visible: hovered; ToolTip.text: qsTr("Arrow") }
            Divider {}
            ColorSwatches {
                colors: ["#1F4FD8", "#000000", "#E5484D", "#2F9E44", "#F5A524"]
                current: win.inkColor
                onPicked: function (c) { win.inkColor = c }
            }
            Divider {}
            OptionButton { label: qsTr("Thin"); active: win.inkWidth === 1; onClicked: win.inkWidth = 1 }
            OptionButton { label: qsTr("Medium"); active: win.inkWidth === 2; onClicked: win.inkWidth = 2 }
            OptionButton { label: qsTr("Thick"); active: win.inkWidth === 4; onClicked: win.inkWidth = 4 }
        }

        // Text ------------------------------------------------------------
        RowLayout {
            visible: win.section === "text"
            spacing: 6
            Caption { text: qsTr("Size") }
            ComboBox {
                Layout.preferredWidth: 84
                Layout.preferredHeight: 36
                model: [8, 9, 10, 11, 12, 14, 16, 18, 24, 36]
                currentIndex: Math.max(0, model.indexOf(win.textSize))
                onActivated: function (i) { win.textSize = model[i] }
                displayText: currentValue + " pt"
            }
            Divider {}
            ColorSwatches {
                colors: ["#000000", "#1F4FD8", "#E5484D", "#2F9E44"]
                current: win.textColor
                onPicked: function (c) { win.textColor = c }
            }
            Divider {}
            Caption { text: qsTr("Click or drag where the text goes") }
        }

        // Sign ------------------------------------------------------------
        RowLayout {
            visible: win.section === "sign"
            spacing: 4
            OptionButton { iconPath: Icons.signNext; label: win.dynamicXfa && win.unsignedFields.length === 0 ? qsTr("Sign document") : qsTr("Sign next field"); key: "Space"
                enabled: backend.loaded; onClicked: win.primaryAction() }
            OptionButton { iconPath: Icons.place; label: qsTr("Place signature"); key: "S"; visible: !win.dynamicXfa
                active: win.tool === "sign"; onClicked: win.tool = win.tool === "sign" ? "select" : "sign" }
            OptionButton { iconPath: Icons.unsign; label: qsTr("Clear all"); enabled: backend.hasSignedSignatures && !backend.busy
                onClicked: clearSignaturesDialog.open()
                ToolTip.visible: hovered; ToolTip.delay: 500
                ToolTip.text: qsTr("Clear every digital signature (right-click one to clear just it)") }
            Divider { visible: !win.dynamicXfa }
            // With the card (a digital signature) or a plain picture of it.
            OptionButton { iconPath: Icons.card; label: qsTr("Card"); visible: !win.dynamicXfa
                active: win.signKind === "card"; onClicked: win.setSignKind("card") }
            OptionButton { iconPath: Icons.picture; label: qsTr("Plain"); visible: !win.dynamicXfa
                active: win.signKind === "plain"; onClicked: win.setSignKind("plain") }
            // A dynamic form's fields take a card signature in any look.
            Divider { visible: !win.dynamicXfa || win.unsignedFields.length > 0 }
            ComboBox {
                id: lookMenu
                visible: !win.dynamicXfa || win.unsignedFields.length > 0
                Layout.preferredWidth: 128
                Layout.preferredHeight: 36
                readonly property var looks: ["standard", "typed", "drawn", "image"]
                // Plain signatures need a look of their own; Standard is the card's.
                model: [qsTr("Standard"), qsTr("Typed"), qsTr("Drawn"), qsTr("Image")]
                currentIndex: Math.max(0, looks.indexOf(win.signLook))
                onActivated: function (i) {
                    win.setSignLook(looks[i])
                    currentIndex = Qt.binding(() => Math.max(0, looks.indexOf(win.signLook)))
                }
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("How the signature looks")
            }
            Rectangle {
                // The chosen look, small.
                visible: lookMenu.visible && win.signLook !== "standard" && win.lookReady(win.signLook)
                Layout.preferredWidth: 84
                Layout.preferredHeight: 28
                radius: Math.min(4, theme.radius)
                color: "white"
                Image {
                    anchors.fill: parent
                    anchors.margins: 3
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    source: parent.visible ? "image://signature/%1/%2".arg(win.signLook).arg(backend.looks.revision) : ""
                }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: lookSetup.openFor(win.signLook) }
            }
            OptionButton { iconPath: Icons.settings; label: qsTr("Set up…"); visible: lookMenu.visible
                onClicked: lookSetup.openFor(win.signLook === "standard" ? "typed" : win.signLook) }
            Divider {}
            OptionButton { iconPath: Icons.panel; label: qsTr("Signatures"); key: "G"; active: win.signaturesVisible
                onClicked: win.signaturesVisible = !win.signaturesVisible }
            OptionButton { iconPath: Icons.verify; label: qsTr("Verify"); onClicked: { backend.verifySignatures(); win.signaturesVisible = true } }
        }

        // Pages -----------------------------------------------------------
        RowLayout {
            visible: win.section === "pages"
            spacing: 4
            OptionButton { iconPath: Icons.rotateLeft; label: qsTr("Rotate left"); key: "Shift+R"; enabled: bar.hasPages; onClicked: backend.rotatePage(win.currentPage, -90) }
            OptionButton { iconPath: Icons.rotateRight; label: qsTr("Rotate right"); key: "R"; enabled: bar.hasPages; onClicked: backend.rotatePage(win.currentPage, 90) }
            Divider {}
            OptionButton { iconPath: Icons.up; label: qsTr("Move up"); key: "Alt+↑"; enabled: bar.hasPages && win.currentPage > 0
                onClicked: { const p = win.currentPage; backend.movePage(p, p - 1); view.showPage(p - 1) } }
            OptionButton { iconPath: Icons.down; label: qsTr("Move down"); key: "Alt+↓"; enabled: bar.hasPages && win.currentPage < backend.pageCount - 1
                onClicked: { const p = win.currentPage; backend.movePage(p, p + 1); view.showPage(p + 1) } }
            Divider {}
            OptionButton { iconPath: Icons.insert; label: qsTr("Insert PDF…"); key: "Ctrl+I"; enabled: bar.hasPages; onClicked: backend.chooseInsert(win.currentPage) }
            OptionButton { iconPath: Icons.blankPage; label: qsTr("Blank page"); key: "Ctrl+B"; enabled: bar.hasPages; onClicked: backend.insertBlankPage(win.currentPage) }
            OptionButton { iconPath: Icons.duplicate; label: qsTr("Duplicate"); enabled: bar.hasPages; onClicked: backend.duplicatePage(win.currentPage) }
            OptionButton { iconPath: Icons.trash; label: qsTr("Delete page"); key: "Ctrl+Del"; enabled: bar.hasPages && backend.pageCount > 1; onClicked: backend.deletePage(win.currentPage) }
            Divider {}
            OptionButton { iconPath: Icons.extract; label: qsTr("Extract…"); enabled: bar.hasPages; onClicked: pagesDialog.openFor("extract") }
            OptionButton { iconPath: Icons.split; label: qsTr("Split…"); enabled: bar.hasPages && backend.pageCount > 1; onClicked: pagesDialog.openFor("split") }
        }

        // Edit ------------------------------------------------------------
        RowLayout {
            visible: win.section === "edit"
            spacing: 4
            OptionButton { iconPath: Icons.watermark; label: qsTr("Watermark…"); enabled: bar.hasPages; onClicked: watermarkDialog.open() }
            OptionButton { iconPath: Icons.header; label: qsTr("Header & footer…"); enabled: bar.hasPages; onClicked: headerFooterDialog.openFor(false) }
            OptionButton { iconPath: Icons.bates; label: qsTr("Bates…"); enabled: bar.hasPages; onClicked: headerFooterDialog.openFor(true) }
            Divider {}
            OptionButton { iconPath: Icons.ocr; label: qsTr("Recognize text"); enabled: bar.hasPages && backend.tools.ocr
                onClicked: backend.recognizeText(ocrLanguage.currentText || "eng")
                ToolTip.visible: hovered && !backend.tools.ocr
                ToolTip.text: qsTr("Needs Tesseract: install tesseract and tesseract-data-eng") }
            ComboBox {
                id: ocrLanguage
                visible: backend.tools.ocr && backend.tools.ocrLanguages.length > 1
                Layout.preferredWidth: 96
                Layout.preferredHeight: 36
                model: backend.tools.ocrLanguages
                currentIndex: Math.max(0, model.indexOf("eng"))
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: qsTr("The document's language")
            }
            Divider {}
            OptionButton { iconPath: Icons.flatten; label: qsTr("Flatten"); enabled: bar.hasPages; onClicked: backend.flatten()
                ToolTip.visible: hovered; ToolTip.delay: 500; ToolTip.text: qsTr("Make comments and filled-in fields part of the page") }
            OptionButton { iconPath: Icons.compress; label: qsTr("Reduce size"); enabled: bar.hasPages; onClicked: backend.compress(backend.tools.compressImages)
                ToolTip.visible: hovered; ToolTip.delay: 500
                ToolTip.text: backend.tools.compressImages ? qsTr("Repack the file and resample pictures to 150 dpi")
                                                           : qsTr("Repack the file (install Ghostscript to also shrink pictures)") }
            Divider {}
            OptionButton { iconPath: Icons.lock; label: backend.encrypted ? qsTr("Remove password") : qsTr("Protect…"); enabled: bar.hasPages
                onClicked: backend.encrypted ? backend.unprotect() : protectDialog.open() }
            OptionButton { iconPath: Icons.info; label: qsTr("Properties…"); enabled: backend.loaded; onClicked: propertiesDialog.open() }
        }

        // View ------------------------------------------------------------
        RowLayout {
            visible: win.section === "view"
            spacing: 4
            TextField {
                id: searchField
                visible: !win.dynamicXfa
                Layout.preferredWidth: 200
                Layout.preferredHeight: 36
                topPadding: 0
                bottomPadding: 0
                placeholderText: qsTr("Find")
                font.pixelSize: 13
                onTextEdited: win.runSearch(text)
                Keys.onReturnPressed: function (event) { win.stepSearch(event.modifiers & Qt.ShiftModifier ? -1 : 1) }
                Keys.onEnterPressed: function (event) { win.stepSearch(event.modifiers & Qt.ShiftModifier ? -1 : 1) }
                Keys.onEscapePressed: { win.searchHits = []; text = ""; view.forceActiveFocus() }
            }
            Caption {
                visible: searchField.visible && searchField.text.length > 0
                text: win.searchHits.length === 0 ? qsTr("No matches")
                                                  : qsTr("%1 of %2").arg(win.searchIndex + 1).arg(win.searchHits.length)
            }
            Divider { visible: searchField.visible }
            OptionButton { iconPath: Icons.zoomOut; label: qsTr("Zoom out"); key: "−"; onClicked: view.zoomBy(1 / 1.2) }
            OptionButton { iconPath: Icons.zoomIn; label: qsTr("Zoom in"); key: "+"; onClicked: view.zoomBy(1.2) }
            OptionButton { iconPath: Icons.fitWidth; label: qsTr("Fit width"); key: "0"; onClicked: view.setZoom(1.0) }
            OptionButton { iconPath: Icons.fitPage; label: qsTr("Fit page"); key: "9"; onClicked: view.fitPage() }
        }
    }
}
