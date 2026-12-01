import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// One form field over the rendered page. The page image shows the field's
// value as the PDF draws it; this item makes it clickable and, for text,
// puts an editor on top while typing.
Item {
    id: root
    property var field
    property real pageWidth
    property real pageHeight
    property real pixelsPerPoint: 1
    property bool editing: false
    property bool cancelled: false   // set by Escape or Tab so losing focus doesn't commit twice

    readonly property bool fillable: !field.readOnly && field.kind !== "push"
    readonly property bool isSignature: field.kind === "signature"
    // Signed, or a plain signature (a picture) already sits on it.
    readonly property bool signedOrCovered: isSignature && (field.signed || win.coveredByPicture(field))
    readonly property real fontPixels: {
        const size = field.fontSize > 0 ? field.fontSize * pixelsPerPoint : Math.min(height * 0.62, 12 * pixelsPerPoint)
        return Math.max(8, Math.round(size))
    }

    x: field.rect.x * pageWidth
    y: field.rect.y * pageHeight
    width: Math.max(6, field.rect.w * pageWidth)
    height: Math.max(6, field.rect.h * pageHeight)
    z: editing ? 10 : 1
    // A field under a plain signature steps aside, so the picture can be
    // selected (and deleted) like any annotation.
    visible: (win.tool === "select" || isSignature) && !(isSignature && !field.signed && signedOrCovered)

    // Tab focuses a field: text opens its editor; checkboxes, radio buttons,
    // and choices take the focus and act on Enter.
    function focusFromKeyboard() {
        if (field.kind === "text") activate()
        else keyTarget.forceActiveFocus()
    }

    // A commit rebuilds the field items; a keyboard user keeps their place.
    function refocusAfterCommit() {
        if (!keyTarget.activeFocus) return
        // win.focusField outlives this item, which the commit destroys.
        Qt.callLater(win.focusField, field.page, field.id)
    }

    function activate() {
        if (!fillable) return
        if (field.kind === "text") {
            cancelled = false
            editing = true
        } else if (field.kind === "check") {
            Qt.callLater(backend.setFieldChecked, field.page, field.id, !field.checked)
            refocusAfterCommit()
        } else if (field.kind === "radio") {
            Qt.callLater(backend.setFieldChecked, field.page, field.id, true)
            refocusAfterCommit()
        } else if (field.kind === "choice") {
            choiceMenu.popup(0, height)
        } else if (isSignature && !signedOrCovered) {
            win.signAt({ field: field.name, page: field.page })
        } else if (isSignature) {
            win.signaturesVisible = true
        }
    }

    // The commit rebuilds every field item, so the next field is picked
    // once that has happened, or its editor would be destroyed with it.
    function commitAndMove(text, backwards) {
        cancelled = true
        const page = field.page, id = field.id
        commit(text)
        Qt.callLater(win.nextField, page, id, backwards)
    }

    function commit(text) {
        editing = false
        if (text !== field.value)
            Qt.callLater(backend.setFieldText, field.page, field.id, text)
    }

    Component.onCompleted: {
        if (win.pendingField && win.pendingField.page === field.page && win.pendingField.id === field.id) {
            win.pendingField = null
            Qt.callLater(focusFromKeyboard)
        }
    }
    Connections {
        target: win
        function onPendingFieldChanged() {
            if (win.pendingField && win.pendingField.page === root.field.page && win.pendingField.id === root.field.id) {
                win.pendingField = null
                root.focusFromKeyboard()
            }
        }
    }

    // Fillable fields are tinted, like other PDF readers do, so the
    // form shows what can be typed into.
    Rectangle {
        anchors.fill: parent
        visible: root.fillable && !root.editing
        color: root.isSignature ? Qt.alpha(theme.accent, root.signedOrCovered ? 0 : 0.16) : Qt.alpha(theme.accent, hover.hovered ? 0.22 : 0.10)
        border.width: hover.hovered || (root.isSignature && !root.signedOrCovered) ? 1 : 0
        border.color: theme.accent
        radius: Math.min(2, theme.radius)
    }

    Label {
        anchors.centerIn: parent
        visible: root.isSignature && !root.signedOrCovered && root.height > 18
        text: qsTr("Sign here (Space)")
        color: Qt.darker(theme.accent, 1.8)
        font.pixelSize: Math.max(9, Math.min(14, root.height / 4))
    }

    Item {
        id: keyTarget
        anchors.fill: parent
        onActiveFocusChanged: {
            if (activeFocus) win.focusedField = { page: root.field.page, id: root.field.id }
            else if (win.focusedField && win.focusedField.id === root.field.id && win.focusedField.page === root.field.page)
                win.focusedField = null
        }
        Keys.onReturnPressed: root.activate()
        Keys.onEnterPressed: root.activate()
        Keys.onEscapePressed: keyTarget.focus = false
        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            visible: keyTarget.activeFocus
            color: "transparent"
            border.color: theme.accent
            border.width: 2
            radius: Math.min(4, theme.radius)
        }
    }

    HoverHandler { id: hover; cursorShape: root.fillable ? (field.kind === "text" ? Qt.IBeamCursor : Qt.PointingHandCursor) : Qt.ArrowCursor }

    MouseArea {
        anchors.fill: parent
        enabled: root.fillable && !root.editing
        onClicked: root.activate()
    }

    // Right-click a signature for its menu, even when it's locked.
    MouseArea {
        anchors.fill: parent
        enabled: root.isSignature && !root.editing
        acceptedButtons: Qt.RightButton
        onClicked: {
            let full = root.field
            for (const s of backend.signatures)
                if (s.name === root.field.name) full = s
            signatureMenu.openFor(full)
        }
    }

    ToolTip.visible: hover.hovered && !root.editing && (field.label || "").length > 0
    ToolTip.delay: 600
    ToolTip.text: field.label || ""

    Loader {
        anchors.fill: parent
        active: root.editing
        sourceComponent: field.multiline ? multiEditor : singleEditor
        onLoaded: item.forceActiveFocus()
    }

    Component {
        id: singleEditor
        TextField {
            text: root.field.value
            font.pixelSize: root.fontPixels
            echoMode: root.field.password ? TextInput.Password : TextInput.Normal
            maximumLength: root.field.maxLength > 0 ? root.field.maxLength : 32767
            leftPadding: 3
            rightPadding: 3
            topPadding: 0
            bottomPadding: 0
            verticalAlignment: TextInput.AlignVCenter
            color: "black"
            selectByMouse: true
            background: Rectangle { color: "white"; border.color: theme.accent; border.width: 2 }
            Component.onCompleted: selectAll()
            onAccepted: root.commit(text)
            onActiveFocusChanged: if (!activeFocus && root.editing && !root.cancelled) root.commit(text)
            Keys.onEscapePressed: { root.cancelled = true; root.editing = false }
            Keys.onTabPressed: root.commitAndMove(text, false)
            Keys.onBacktabPressed: root.commitAndMove(text, true)
        }
    }

    Component {
        id: multiEditor
        ScrollView {
            background: Rectangle { color: "white"; border.color: theme.accent; border.width: 2 }
            function forceActiveFocus() { area.forceActiveFocus() }
            TextArea {
                id: area
                text: root.field.value
                font.pixelSize: root.fontPixels
                color: "black"
                wrapMode: TextEdit.Wrap
                leftPadding: 3
                topPadding: 2
                background: null
                selectByMouse: true
                onActiveFocusChanged: if (!activeFocus && root.editing && !root.cancelled) root.commit(text)
                Keys.onEscapePressed: { root.cancelled = true; root.editing = false }
                Keys.onPressed: function (event) {
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                        event.accepted = true
                        root.commit(text)
                    }
                }
                Keys.onTabPressed: root.commitAndMove(text, false)
                Keys.onBacktabPressed: root.commitAndMove(text, true)
            }
        }
    }

    AppMenu {
        id: choiceMenu
        width: Math.max(root.width, 280)
        Repeater {
            model: root.field.choices || []
            delegate: MenuItem {
                required property var modelData
                required property int index
                text: modelData
                checkable: true
                checked: (root.field.current || []).indexOf(index) >= 0
                onTriggered: {
                    Qt.callLater(backend.setFieldChoice, root.field.page, root.field.id, index)
                    root.refocusAfterCommit()
                }
            }
        }
    }
}
