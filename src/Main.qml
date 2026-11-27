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
    property bool sidebarVisible: true
    property bool signaturesVisible: false
    property bool searchVisible: false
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

    readonly property bool modalOpen: signDialog.visible || passwordDialog.visible || textDialog.visible || updateDialog.visible
                                      || discardDialog.visible || helpVisible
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
            if (!s.signed) list.push(s)
        return list
    }

    function setTool(name) {
        if (dynamicXfa && name !== "select" && name !== "sign") {
            toast(qsTr("Annotations aren't available on dynamic XFA forms; Acrobat redraws their pages from the form."), false)
            return
        }
        if (dynamicXfa && name === "sign") {
            signDialog.openFor({ page: currentPage, invisible: true })
            return
        }
        tool = (tool === name && name !== "select") ? "select" : name
        selected = null
    }

    function toast(message, isError) { toaster.show(message, isError) }

    // Space: sign the next empty signature field, or place a new stamp.
    function primaryAction() {
        if (!backend.loaded) { backend.chooseFile(); return }
        if (dynamicXfa) {
            signDialog.openFor({ page: currentPage, invisible: true })
            return
        }
        if (unsignedFields.length > 0) {
            const f = unsignedFields[0]
            view.ensureVisible(f.page, f.rect)
            signDialog.openFor({ field: f.name, page: f.page })
        } else {
            setTool("sign")
            toast(qsTr("Click where the signature goes, or drag its box. Enter puts it in the middle of the page."))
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
    Shortcut { sequences: [StandardKey.Open]; context: Qt.ApplicationShortcut; enabled: !win.modalOpen; onActivated: win.guarded(backend.chooseFile) }
    Shortcut { sequences: [StandardKey.Save]; context: Qt.ApplicationShortcut; enabled: !win.modalOpen && backend.loaded; onActivated: backend.save() }
    Shortcut { sequence: "Ctrl+Shift+S"; context: Qt.ApplicationShortcut; enabled: !win.modalOpen && backend.loaded; onActivated: backend.saveAs() }
    Shortcut { sequences: [StandardKey.Undo]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: backend.undo() }
    // Ctrl+Shift+Z is StandardKey.Redo on Linux; naming a key twice makes Qt
    // treat it as ambiguous and fire neither.
    Shortcut { sequences: ["Ctrl+Shift+Z", "Ctrl+Y"]; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: backend.redo() }
    Shortcut { sequence: "Esc"; context: Qt.ApplicationShortcut; enabled: win.keysFree && (win.tool !== "select" || win.selected !== null || win.searchVisible); onActivated: { win.tool = "select"; win.selected = null; win.searchVisible = false; win.searchHits = [] } }
    Shortcut { sequence: "V"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("select") }
    Shortcut { sequence: "H"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("highlight") }
    Shortcut { sequence: "N"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("note") }
    Shortcut { sequence: "D"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("draw") }
    Shortcut { sequence: "T"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("text") }
    Shortcut { sequence: "S"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.setTool("sign") }
    Shortcut { sequence: "G"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: win.signaturesVisible = !win.signaturesVisible }
    Shortcut { sequence: "U"; context: Qt.ApplicationShortcut; enabled: win.keysFree; onActivated: updateDialog.open() }
    Shortcut { sequence: "B"; context: Qt.ApplicationShortcut; enabled: win.keysFree; onActivated: win.sidebarVisible = !win.sidebarVisible }
    Shortcut { sequences: [StandardKey.Find]; context: Qt.ApplicationShortcut; enabled: backend.loaded && !win.modalOpen && !win.dynamicXfa; onActivated: { win.searchVisible = true; topBar.focusSearch() } }
    // A bare slash is typed text inside a field, so it only finds when keys are free.
    Shortcut { sequence: "/"; context: Qt.ApplicationShortcut; enabled: win.docKeys && !win.dynamicXfa; onActivated: { win.searchVisible = true; topBar.focusSearch() } }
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
    Shortcut { sequence: "Ctrl+I"; context: Qt.ApplicationShortcut; enabled: win.docKeys; onActivated: backend.chooseInsert(win.currentPage) }
    Shortcut { sequences: ["Del", "Backspace"]; context: Qt.ApplicationShortcut; enabled: win.docKeys && win.selected !== null; onActivated: { backend.removeAnnotation(win.selected.page, win.selected.index); win.selected = null } }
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

            TopBar {
                id: topBar
                Layout.fillWidth: true
                visible: backend.loaded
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

                PageThumbnails {
                    Layout.fillHeight: true
                    Layout.preferredWidth: win.width < 820 ? 120 : 168
                    visible: backend.loaded && win.sidebarVisible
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
            }
        }

        EmptyState {
            anchors.fill: parent
            visible: !backend.loaded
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

    UpdateDialog { id: updateDialog }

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
        Label { width: Math.min(360, win.width - 96); wrapMode: Text.Wrap; text: qsTr("%1 has changes that aren't saved.").arg(backend.fileName) }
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
