import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1200
    height: 860
    minimumWidth: 720
    minimumHeight: 500
    visible: true
    title: backend.loaded ? (backend.dirty ? "• " : "") + backend.fileName + " — YuzuPDF" : "YuzuPDF"
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    // select, highlight, note, draw, text, sign
    property string tool: "select"
    property bool helpVisible: false
    property bool signaturesVisible: false
    // The rail action whose options show along the top: select, highlight,
    // note, draw, text, sign, pages, view. `tool` is what the pointer does.
    property string section: "select"
    readonly property bool searchVisible: section === "view"

    // Tool options, kept between runs.
    property alias highlightKind: toolSettings.highlightKind
    property alias highlightColor: toolSettings.highlightColor
    property alias markColor: toolSettings.markColor
    property alias noteColor: toolSettings.noteColor
    property alias inkColor: toolSettings.inkColor
    property alias inkWidth: toolSettings.inkWidth
    property alias textColor: toolSettings.textColor
    property alias textSize: toolSettings.textSize
    property alias drawShape: toolSettings.drawShape
    Settings {
        id: toolSettings
        category: "tools"
        property string highlightKind: "highlight"
        property string highlightColor: "#FFE45C"
        property string markColor: "#E5484D"
        property string noteColor: "#FFD60A"
        property string inkColor: "#1F4FD8"
        property real inkWidth: 2
        property string textColor: "#000000"
        property real textSize: 12
        property string drawShape: "pen" // pen, rectangle, ellipse, line, arrow
        property alias railExpanded: rail.expanded
    }

    // How signatures are made: "card" (signed with the CAC or PIV card) or
    // "plain" (a picture of the signature, no card); and how they look:
    // standard (card only), typed, drawn, or image.
    property alias signKind: signSettings.kind
    property alias signLook: signSettings.look
    Settings {
        id: signSettings
        category: "signatureLook"
        property string kind: "card"
        property string look: "standard"
    }
    function setSignKind(kind) {
        signKind = kind
        if (kind === "plain" && signLook === "standard")
            signLook = lookReady("drawn") ? "drawn" : lookReady("image") ? "image" : "typed"
    }
    // Picking a look that isn't made yet opens its setup.
    function setSignLook(look) {
        if (look === "standard" && signKind === "plain") {
            toast(qsTr("A plain signature is a picture of your signature: type it, draw it, or use an image."), false)
            return
        }
        signLook = look
        if (!lookReady(look))
            lookSetup.openFor(look)
    }
    // Reads revision so bindings that call this follow changes.
    function lookReady(look) { return backend.looks.revision >= 0 && backend.looks.ready(look) }

    // A signature into a field ({field, page}) or a new box ({page, rect}),
    // the kind and look chosen under Sign.
    function signAt(target) {
        if (dynamicXfa || target.invisible) {
            signDialog.openFor(target)
            return
        }
        if (signKind === "plain") {
            if (!lookReady(signLook)) {
                lookSetup.openFor(signLook, target)
                return
            }
            const params = { look: signLook }
            if (target.field) params.field = target.field
            else { params.page = target.page; params.rect = target.rect }
            backend.addPlainSignature(params)
            tool = "select"
            return
        }
        signDialog.openFor(target)
    }

    // Picking an action on the rail shows its options; the annotation
    // actions also arm their tool, the others leave the pointer selecting.
    function setSection(name) {
        if (dynamicXfa && ["highlight", "note", "draw", "text", "pages", "edit"].indexOf(name) >= 0) {
            toast(qsTr("Annotations and page changes aren't available on dynamic XFA forms; Acrobat redraws their pages from the form."), false)
            return
        }
        section = name
        tool = ["highlight", "note", "draw", "text"].indexOf(name) >= 0 ? name : "select"
        selected = null
        if (name === "view")
            Qt.callLater(topBar.focusSearch)
    }
    property real zoom: 1.0
    property var selected: null          // {page, index} of the selected annotation
    property var pendingField: null      // {page, id} to start editing once it exists
    property var focusedField: null      // {page, id} of a checkbox or choice holding the keyboard focus
    property var searchHits: []
    property int searchIndex: -1
    property int currentPage: view.currentPage
    property bool quitting: false
    property bool savingSignature: false // Save As opened by a finished signature
    property var afterSave: null
    property int xfaPage: 0              // the dynamic XFA page last clicked         // what to do once a save asked for by the discard dialog lands

    readonly property bool modalOpen: signDialog.visible || lookSetup.visible || passwordDialog.visible || textDialog.visible || updateDialog.visible
                                      || discardDialog.visible || helpVisible || newDialog.visible || watermarkDialog.visible
                                      || headerFooterDialog.visible || protectDialog.visible || propertiesDialog.visible
                                      || printDialog.visible || pagesDialog.visible || clearSignaturesDialog.visible
                                      || aboutDialog.visible
    // Single-key shortcuts stand down while the user is typing.
    readonly property bool typing: activeFocusItem !== null && activeFocusItem !== undefined
                                   && (("cursorPosition" in activeFocusItem)
                                       || (activeFocusItem === xfaKeys && backend.xfaFocused))
    readonly property bool dynamicXfa: backend.xfaKind === "dynamic"

    function focusXfa() { xfaKeys.forceActiveFocus() }
    readonly property bool keysFree: !modalOpen && !typing
    readonly property bool docKeys: keysFree && backend.loaded && !backend.busy

    readonly property var unsignedFields: {
        const list = []
        for (const s of backend.signatures)
            if (!s.signed && !coveredByPicture(s)) list.push(s)
        return list
    }

    // A plain signature already sits on this empty field.
    function coveredByPicture(field) {
        if (backend.generation < 0 || !field.rect) return false
        const cx = field.rect.x + field.rect.w / 2, cy = field.rect.y + field.rect.h / 2
        for (const a of backend.annotations(field.page))
            if (a.type === "stamp" && cx >= a.rect.x && cx <= a.rect.x + a.rect.w && cy >= a.rect.y && cy <= a.rect.y + a.rect.h)
                return true
        return false
    }

    // The single-key shortcuts: an action's section, and for S straight to
    // placing a signature.
    function setTool(name) {
        // A dynamic form has no page to drag a box out on; its own
        // signature fields are where signatures go.
        if (dynamicXfa && name === "sign") {
            section = "sign"
            primaryAction()
            return
        }
        if (tool === name && name !== "select") {
            setSection("select")
            return
        }
        setSection(name)
        if (name === "sign")
            tool = "sign"
    }

    function toast(message, isError) { toaster.show(message, isError) }

    // The selection is an annotation ({page, index}) or the watermark
    // ({page, watermark: true}).
    function deleteSelected() {
        const s = selected
        selected = null
        if (!s) return
        if (s.watermark) backend.removeMarks("watermark")
        else backend.removeAnnotation(s.page, s.index)
    }
    // Turns the selected object a quarter turn (or any number of degrees).
    function turnSelected(degrees) {
        const s = selected
        if (!s) return
        if (s.watermark) {
            const f = backend.watermarkFrame(s.page)
            if (f.w) backend.transformWatermark(s.page, Qt.rect(f.x, f.y, f.w, f.h), f.rotation + degrees)
            return
        }
        for (const a of backend.annotations(s.page)) {
            if (a.index !== s.index) continue
            if (!a.rotatable) { toast(qsTr("A sticky note or highlight can't be turned."), false); return }
            // Turning a quarter, the box keeps its look on screen: swap
            // width and height in points, about the same middle.
            backend.transformAnnotation(s.page, s.index, Qt.rect(a.box.x, a.box.y, a.box.w, a.box.h), a.rotation + degrees)
        }
    }
    readonly property bool selectionTurnable: {
        const s = selected
        if (!s || backend.generation < 0) return false
        if (s.watermark) return true
        for (const a of backend.annotations(s.page)) if (a.index === s.index) return a.rotatable === true
        return false
    }

    // Space: sign the next empty signature field, or place a new stamp.
    function primaryAction() {
        if (!backend.loaded) { backend.chooseFile(); return }
        if (dynamicXfa && unsignedFields.length === 0) {
            signDialog.openFor({ page: currentPage, invisible: true })
            return
        }
        if (unsignedFields.length > 0) {
            const f = unsignedFields[0]
            view.ensureVisible(f.page, f.rect)
            signAt({ field: f.name, page: f.page })
        } else {
            setTool("sign")
            toast(qsTr("Drag out the box where the signature goes. Enter puts it in the middle of the page."))
        }
    }

    function guarded(action) {
        if (backend.dirty) {
            discardDialog.then = action
            discardDialog.open()
        } else {
            action()
        }
    }

    function requestQuit() { guarded(function () { quitting = true; Qt.quit() }) }

    // Into the newly installed build, with this document reopened (asks
    // about unsaved changes first).
    function restartApp() {
        guarded(function () {
            if (updater.restart(backend.loaded && !backend.untitled ? backend.filePath : "")) {
                quitting = true
                Qt.quit()
            }
        })
    }

    onClosing: function (close) {
        if (backend.dirty && !quitting) {
            close.accepted = false
            requestQuit()
        }
    }

    function runSearch(text) {
        searchHits = text.length > 0 ? backend.search(text) : []
        searchIndex = searchHits.length > 0 ? 0 : -1
        if (searchIndex >= 0) view.showRect(searchHits[0].page, searchHits[0].rect)
    }

    function stepSearch(delta) {
        if (searchHits.length === 0) return
        searchIndex = (searchIndex + delta + searchHits.length) % searchHits.length
        view.showRect(searchHits[searchIndex].page, searchHits[searchIndex].rect)
    }

    function focusField(page, id) { pendingField = { page: page, id: id } }

    // Tab from a field moves to the next fillable one, across pages.
    function nextField(page, id, backwards) {
        const all = []
        for (let p = 0; p < backend.pageCount; ++p)
            for (const f of backend.fields(p))
                if (!f.readOnly && f.kind !== "push" && f.kind !== "signature") all.push(f)
        if (all.length === 0) return
        let at = all.findIndex(f => f.page === page && f.id === id)
        at = (at + (backwards ? -1 : 1) + all.length) % all.length
        view.ensureVisible(all[at].page, all[at].rect)
        pendingField = { page: all[at].page, id: all[at].id }
    }

    Connections {
        target: backend
        function onErrorOccurred(message) { win.toast(message, true) }
        function onNotice(message) { win.toast(message, false) }
        function onPasswordRequested(retry) { passwordDialog.retry = retry; passwordDialog.open() }
        function onDocumentChanged() {
            if (win.selected && win.selected.page >= backend.pageCount) win.selected = null
        }
        function onSigningFinished(ok, message, badPin) {
            if (ok) {
                signDialog.close()
                win.tool = "select"
                win.signaturesVisible = true
                win.toast(message, false)
                // A signature isn't done until it's in a file: go straight to
                // Save As, even if this document was saved before.
                win.savingSignature = true
                backend.saveAs()
            } else {
                signDialog.fail(message, badPin)
            }
        }
        function onSaved(path) {
            win.savingSignature = false
            const f = win.afterSave
            win.afterSave = null
            if (f) f()
        }
        function onSaveCancelled() {
            win.afterSave = null
            if (win.savingSignature) {
                win.savingSignature = false
                win.toast(qsTr("Not saved yet: the signed copy is only in this window. Press Ctrl+S to save it."), true)
            }
        }
    }

    // ── Shortcuts ────────────────────────────────────────────────────────
    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; enabled: win.keysFree || win.helpVisible; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; enabled: win.keysFree; onActivated: win.requestQuit() }
    Shortcut { sequences: [StandardKey.Quit]; context: Qt.ApplicationShortcut; onActivated: win.requestQuit() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; enabled: win.keysFree && !backend.busy; onActivated: win.primaryAction() }
    Shortcut { sequences: [StandardKey.New]; context: Qt.ApplicationShortcut; enabled: !win.modalOpen && !backend.busy; onActivated: newDialog.open() }
    Shortcut { sequences: [StandardKey.Print]; context: Qt.ApplicationShortcut; enabled: !win.modalOpen && backend.loaded && !backend.busy; onActivated: printDialog.open() }
    Shortcut { sequence: "E"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setSection(win.section === "edit" ? "select" : "edit") }
    Shortcut { sequences: [StandardKey.Open]; context: Qt.ApplicationShortcut; enabled: !win.modalOpen; onActivated: win.guarded(backend.chooseFile) }
    Shortcut { sequences: [StandardKey.Save]; context: Qt.ApplicationShortcut; enabled: !win.modalOpen && backend.loaded; onActivated: backend.save() }
    Shortcut { sequence: "Ctrl+Shift+S"; context: Qt.ApplicationShortcut; enabled: !win.modalOpen && backend.loaded; onActivated: backend.saveAs() }
    Shortcut { sequences: [StandardKey.Undo]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: backend.undo() }
    // Ctrl+Shift+Z is StandardKey.Redo on Linux; naming a key twice makes Qt
    // treat it as ambiguous and fire neither.
    Shortcut { sequences: ["Ctrl+Shift+Z", "Ctrl+Y"]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: backend.redo() }
    Shortcut { sequence: "Esc"; context: Qt.ApplicationShortcut; enabled: win.keysFree && (win.section !== "select" || win.tool !== "select" || win.selected !== null); onActivated: { win.setSection("select"); win.searchHits = [] } }
    Shortcut { sequence: "P"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setSection(win.section === "pages" ? "select" : "pages") }
    Shortcut { sequence: "F"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setSection(win.section === "view" ? "select" : "view") }
    Shortcut { sequence: "9"; context: Qt.ApplicationShortcut; enabled: win.keysFree; onActivated: view.fitPage() }
    Shortcut { sequence: "F10"; context: Qt.ApplicationShortcut; enabled: !win.modalOpen; onActivated: topBar.openMenu() }
    Shortcut { sequence: "V"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("select") }
    Shortcut { sequence: "H"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("highlight") }
    Shortcut { sequence: "N"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("note") }
    Shortcut { sequence: "D"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("draw") }
    Shortcut { sequence: "T"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("text") }
    Shortcut { sequence: "S"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("sign") }
    Shortcut { sequence: "G"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.signaturesVisible = !win.signaturesVisible }
    Shortcut { sequence: "U"; context: Qt.ApplicationShortcut; enabled: win.keysFree; onActivated: updateDialog.open() }
    Shortcut { sequences: [StandardKey.Find]; context: Qt.ApplicationShortcut; enabled: backend.loaded && !win.modalOpen && !win.dynamicXfa; onActivated: { win.setSection("view"); topBar.focusSearch() } }
    // A bare slash is typed text inside a field, so it only finds when keys are free.
    Shortcut { sequence: "/"; context: Qt.ApplicationShortcut; enabled: win.docKeys && !win.dynamicXfa; onActivated: { win.setSection("view"); topBar.focusSearch() } }
    Shortcut { sequences: ["+", "=", StandardKey.ZoomIn]; context: Qt.ApplicationShortcut; enabled: win.keysFree; onActivated: view.zoomBy(1.2) }
    Shortcut { sequences: ["-", StandardKey.ZoomOut]; context: Qt.ApplicationShortcut; enabled: win.keysFree; onActivated: view.zoomBy(1 / 1.2) }
    Shortcut { sequence: "0"; context: Qt.ApplicationShortcut; enabled: win.keysFree; onActivated: view.setZoom(1.0) }
    Shortcut { sequences: ["J", "Down"]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: view.scrollBy(80) }
    Shortcut { sequences: ["K", "Up"]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: view.scrollBy(-80) }
    Shortcut { sequences: ["PgDown", "L", "Right"]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: view.showPage(win.currentPage + 1) }
    Shortcut { sequences: ["PgUp", "Left"]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: view.showPage(win.currentPage - 1) }
    Shortcut { sequences: ["Home"]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: view.showPage(0) }
    Shortcut { sequences: ["End"]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: view.showPage(backend.pageCount - 1) }
    Shortcut { sequence: "Tab"; context: Qt.ApplicationShortcut; enabled: win.docKeys
        onActivated: { win.tool = "select"; const f = win.focusedField; win.nextField(f ? f.page : -1, f ? f.id : -1, false) } }
    Shortcut { sequence: "Shift+Tab"; context: Qt.ApplicationShortcut; enabled: win.docKeys
        onActivated: { win.tool = "select"; const f = win.focusedField; win.nextField(f ? f.page : -1, f ? f.id : -1, true) } }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: backend.rotatePage(win.currentPage, 90) }
    Shortcut { sequence: "Shift+R"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: backend.rotatePage(win.currentPage, -90) }
    Shortcut { sequence: "Ctrl+Del"; context: Qt.ApplicationShortcut; enabled: win.docKeys && backend.pageCount > 1; onActivated: backend.deletePage(win.currentPage) }
    Shortcut { sequence: "Alt+Up"; context: Qt.ApplicationShortcut; enabled: win.docKeys && win.currentPage > 0; onActivated: { const p = win.currentPage; backend.movePage(p, p - 1); view.showPage(p - 1) } }
    Shortcut { sequence: "Alt+Down"; context: Qt.ApplicationShortcut; enabled: win.docKeys && win.currentPage < backend.pageCount - 1; onActivated: { const p = win.currentPage; backend.movePage(p, p + 1); view.showPage(p + 1) } }
    Shortcut { sequence: "Ctrl+B"; context: Qt.ApplicationShortcut; enabled: win.docKeys && !win.dynamicXfa; onActivated: backend.insertBlankPage(win.currentPage) }
    Shortcut { sequence: "Ctrl+I"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: backend.chooseInsert(win.currentPage) }
    Shortcut { sequences: ["Del", "Backspace"]; context: Qt.ApplicationShortcut; enabled: win.docKeys && win.selected !== null; onActivated: win.deleteSelected() }
    Shortcut { sequences: ["Return", "Enter"]; context: Qt.ApplicationShortcut; enabled: win.docKeys && win.tool === "sign"; onActivated: view.placeStampInMiddle() }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Always there, so the yuzu menu (About, Update, Exit) is
            // reachable from the start page too.
            TopBar {
                id: topBar
                Layout.fillWidth: true
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: xfaText.implicitHeight + 16
                visible: backend.loaded && backend.xfaKind === "dynamic"
                color: "#3a2f0b"
                Label {
                    id: xfaText
                    anchors.fill: parent
                    anchors.margins: 8
                    wrapMode: Text.Wrap
                    color: "#ffe9a8"
                    text: qsTr("This is a dynamic XFA form. Its pages are laid out by PDFium's XFA engine.")
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                ToolRail {
                    id: rail
                    Layout.fillHeight: true
                    Layout.preferredWidth: implicitWidth
                    visible: backend.loaded
                }

                PageThumbnails {
                    Layout.fillHeight: true
                    Layout.preferredWidth: win.width < 820 ? 120 : 168
                    // Thumbnails are for working on pages, so they show with Pages.
                    visible: backend.loaded && win.section === "pages"
                }

                PageView {
                    id: view
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: backend.loaded
                }

                SignaturesPanel {
                    Layout.fillHeight: true
                    Layout.preferredWidth: Math.min(320, win.width * 0.36)
                    visible: backend.loaded && win.signaturesVisible
                }

                // The start page, where the document goes.
                EmptyState {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: !backend.loaded
                }
            }
        }

        DropArea {
            anchors.fill: parent
            keys: ["text/uri-list"]
            onDropped: function (drop) {
                if (drop.hasUrls && drop.urls.length > 0) {
                    const url = drop.urls[0].toString()
                    win.guarded(function () { backend.open(url) })
                }
            }
        }

        Toaster { id: toaster }

        Rectangle {
            anchors.fill: parent
            visible: backend.busy && !signDialog.visible
            color: "#99000000"
            ColumnLayout {
                anchors.centerIn: parent
                BusyIndicator { Layout.alignment: Qt.AlignHCenter; running: parent.visible }
                Label { text: backend.busyText; color: "white" }
            }
            MouseArea { anchors.fill: parent }
        }

        HelpOverlay { anchors.fill: parent; visible: win.helpVisible }
    }

    SignDialog { id: signDialog }

    SignatureSetupDialog { id: lookSetup }

    UpdateDialog { id: updateDialog }

    AboutDialog { id: aboutDialog }

    Connections {
        target: backend.looks
        function onErrorOccurred(message) { win.toast(message, true) }
    }

    Connections {
        target: updater
        function onErrorOccurred(message) { win.toast(message, true) }
    }

    // Keys for a dynamic XFA field while it has the focus. Shortcuts stand
    // down then (see typing), so letters, Tab, and Enter reach the form.
    Item {
        id: xfaKeys
        objectName: "xfaKeys"
        Keys.onPressed: function (event) {
            if (backend.xfaKey(win.xfaPage, event.key, event.text, event.modifiers))
                event.accepted = true
        }
    }

    TextEntryDialog { id: textDialog }

    // Right-click on a signature (on the page or in the Signatures panel),
    // as in Acrobat: clear it, or remove its field.
    AppMenu {
        id: signatureMenu
        property var target: null
        function openFor(field) { target = field; popup() }
        YuzuMenuItem { text: qsTr("Go to signature"); enabled: signatureMenu.target !== null
            onTriggered: view.showRect(signatureMenu.target.page, signatureMenu.target.rect) }
        YuzuMenuItem { text: qsTr("Sign this field…"); visible: signatureMenu.target !== null && !signatureMenu.target.signed
            height: visible ? implicitHeight : 0
            onTriggered: win.signAt({ field: signatureMenu.target.name, page: signatureMenu.target.page }) }
        YuzuMenuItem { text: qsTr("Validate signature"); visible: signatureMenu.target !== null && signatureMenu.target.signed === true
            height: visible ? implicitHeight : 0
            onTriggered: { backend.verifySignatures(); win.signaturesVisible = true } }
        MenuSeparator {}
        YuzuMenuItem { text: qsTr("Clear signature"); enabled: signatureMenu.target !== null && signatureMenu.target.signed === true
            onTriggered: win.clearSignature(signatureMenu.target, false) }
        YuzuMenuItem { text: qsTr("Remove signature field"); enabled: signatureMenu.target !== null && !win.dynamicXfa
            onTriggered: win.clearSignature(signatureMenu.target, true) }
    }

    // Signatures after this one would read "changed after signing"; say so.
    function clearSignature(target, removeField) {
        const later = backend.signatures.filter(s => s.signed && s.name !== target.name && target.signed
                                                       && s.timestamp > (target.timestamp || 0))
        backend.clearSignature(target.name, removeField)
        if (later.length > 0)
            toast(qsTr("The %n later signature(s) now show a change after signing. Ctrl+Z puts this one back.", "", later.length), false)
    }

    AppDialog {
        id: clearSignaturesDialog
        title: qsTr("Clear all signatures")
        width: Math.min(440, win.width - 32)
        onOpened: removeBoxes.checked = false
        ColumnLayout {
            width: clearSignaturesDialog.availableWidth
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Every digital signature in %1 is taken out, leaving its field empty to sign again. Nothing changes on disk until you save, and Ctrl+Z puts them back.").arg(backend.fileName)
            }
            CheckBox { id: removeBoxes; visible: !win.dynamicXfa; text: qsTr("Remove the signature fields too") }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: "#9a9aa2"
                font.pixelSize: 12
                text: qsTr("Plain signatures (pictures) aren't digital signatures; select one and press Del to remove it.")
            }
        }
        footer: DialogButtonBox {
            Button { text: qsTr("Cancel"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button { text: qsTr("Clear all"); highlighted: true; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
        }
        onAccepted: backend.clearAllSignatures(removeBoxes.checked)
    }
    NewDocumentDialog { id: newDialog }
    WatermarkDialog { id: watermarkDialog }
    HeaderFooterDialog { id: headerFooterDialog }
    ProtectDialog { id: protectDialog }
    PropertiesDialog { id: propertiesDialog }
    PrintDialog { id: printDialog }
    PagesDialog { id: pagesDialog }

    AppDialog {
        id: passwordDialog
        property bool retry: false
        anchors.centerIn: parent
        modal: true
        title: qsTr("Password required")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: { passwordField.text = ""; passwordField.forceActiveFocus() }
        onAccepted: backend.unlock(passwordField.text)
        ColumnLayout {
            spacing: 8
            Label {
                text: passwordDialog.retry ? qsTr("That password didn't work. Try again.") : qsTr("This PDF is protected by a password.")
                color: passwordDialog.retry ? "#ff8a80" : Material.foreground
            }
            TextField {
                id: passwordField
                Layout.preferredWidth: 320
                echoMode: TextInput.Password
                placeholderText: qsTr("Document password")
                onAccepted: passwordDialog.accept()
            }
        }
    }

    AppDialog {
        id: discardDialog
        property var then: null
        anchors.centerIn: parent
        modal: true
        title: qsTr("Unsaved changes")
        width: Math.min(420, win.width - 32)
        Label { width: discardDialog.availableWidth; wrapMode: Text.Wrap; text: qsTr("%1 has changes that aren't saved.").arg(backend.fileName) }
        footer: DialogButtonBox {
            Button { text: qsTr("Cancel"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button { text: qsTr("Discard"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole
                onClicked: { discardDialog.close(); const f = discardDialog.then; discardDialog.then = null; if (f) f() } }
            Button { text: qsTr("Save…"); highlighted: true; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
        }
        onAccepted: { win.afterSave = then; then = null; backend.save() }
        onRejected: then = null
    }
}
