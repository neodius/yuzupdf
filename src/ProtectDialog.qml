import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A password to open the PDF, and what may be done with it once open.
AppDialog {
    id: dialog
    width: Math.min(460, parent.width - 32)
    title: qsTr("Protect with a password")
    readonly property bool restricted: !allowPrint.checked || !allowCopy.checked || !allowEdit.checked || !allowAnnotate.checked
    readonly property string problem: open1.text !== open2.text ? qsTr("The passwords to open don't match.")
                                      : open1.text.length === 0 && !restricted ? qsTr("Set a password, or restrict something.")
                                      : restricted && perm.text.length > 0 && perm.text === open1.text ? qsTr("Use a different password for the permissions.")
                                      : ""

    onOpened: {
        for (const f of [open1, open2, perm]) f.text = ""
        for (const c of [allowPrint, allowCopy, allowEdit, allowAnnotate]) c.checked = true
        open1.forceActiveFocus()
    }

    ColumnLayout {
        width: parent.width
        spacing: 6
        Label { text: qsTr("Password to open"); font.weight: Font.DemiBold }
        TextField { id: open1; Layout.fillWidth: true; echoMode: TextInput.Password; placeholderText: qsTr("Leave empty to let anyone open it") }
        TextField { id: open2; Layout.fillWidth: true; echoMode: TextInput.Password; placeholderText: qsTr("Again"); visible: open1.text.length > 0 }
        Label { text: qsTr("Allow"); font.weight: Font.DemiBold; Layout.topMargin: 8 }
        GridLayout {
            columns: 2
            CheckBox { id: allowPrint; text: qsTr("Printing") }
            CheckBox { id: allowCopy; text: qsTr("Copying text and pictures") }
            CheckBox { id: allowAnnotate; text: qsTr("Comments and filling forms") }
            CheckBox { id: allowEdit; text: qsTr("Changing pages and content") }
        }
        TextField {
            id: perm
            visible: dialog.restricted
            Layout.fillWidth: true
            echoMode: TextInput.Password
            placeholderText: qsTr("Password to lift the restrictions (optional)")
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: dialog.problem ? "#ff8a80" : "#7a7a82"
            text: dialog.problem || qsTr("AES-256, which Acrobat and every current reader open. A forgotten password can't be recovered. Restrictions are honored by well-behaved readers, not enforced by encryption.")
        }
    }
    footer: DialogButtonBox {
        Button { text: qsTr("Cancel"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
        Button { text: qsTr("Protect"); highlighted: true; enabled: dialog.problem === ""; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
    onAccepted: backend.protect({ openPassword: open1.text, permissionsPassword: perm.text, print: allowPrint.checked,
                                  copy: allowCopy.checked, edit: allowEdit.checked, annotate: allowAnnotate.checked })
}
