import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Asks for the text of a note or text box. Ctrl+Enter adds it.
AppDialog {
    id: dialog
    width: Math.min(460, parent.width - 32)
    modal: true
    standardButtons: Dialog.Ok | Dialog.Cancel

    property var callback: null

    function ask(heading, initial, multiline, then) {
        title = heading
        area.text = initial
        callback = then
        open()
    }

    onOpened: area.forceActiveFocus()
    onAccepted: {
        const f = callback
        callback = null
        if (f && area.text.trim().length > 0) Qt.callLater(f, area.text)
    }
    onRejected: callback = null

    ScrollView {
        width: parent.width
        implicitHeight: 140
        TextArea {
            id: area
            wrapMode: TextEdit.Wrap
            placeholderText: qsTr("Type here. Ctrl+Enter adds it.")
            Keys.onPressed: function (event) {
                if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                    event.accepted = true
                    dialog.accept()
                }
            }
        }
    }
}
