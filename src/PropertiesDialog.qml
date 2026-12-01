import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The document's title, author, subject, and keywords, and what it is.
AppDialog {
    id: dialog
    width: Math.min(520, parent.width - 32)
    title: qsTr("Document properties")
    standardButtons: Dialog.Save | Dialog.Cancel
    property var props: ({})

    onOpened: {
        props = backend.properties()
        titleField.text = props.title || ""
        author.text = props.author || ""
        subject.text = props.subject || ""
        keywords.text = props.keywords || ""
        titleField.forceActiveFocus()
    }
    onAccepted: backend.setProperties({ title: titleField.text, author: author.text, subject: subject.text, keywords: keywords.text })

    function inches(points) { return (points / 72).toLocaleString(Qt.locale(), 'f', 2) }

    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 12
        rowSpacing: 4
        Label { text: qsTr("Title") }
        TextField { id: titleField; Layout.fillWidth: true; enabled: !win.dynamicXfa }
        Label { text: qsTr("Author") }
        TextField { id: author; Layout.fillWidth: true; enabled: !win.dynamicXfa }
        Label { text: qsTr("Subject") }
        TextField { id: subject; Layout.fillWidth: true; enabled: !win.dynamicXfa }
        Label { text: qsTr("Keywords") }
        TextField { id: keywords; Layout.fillWidth: true; enabled: !win.dynamicXfa }
        Rectangle { Layout.columnSpan: 2; Layout.fillWidth: true; height: 1; color: "#34343c"; Layout.topMargin: 6; Layout.bottomMargin: 6 }
        component Info: Label { color: "#9a9aa2"; font.pixelSize: 13; Layout.fillWidth: true; elide: Text.ElideMiddle }
        Info { text: qsTr("File") }
        Info { text: dialog.props.file || "" }
        Info { text: qsTr("Pages") }
        Info { text: qsTr("%1, first %2 × %3 in").arg(dialog.props.pages).arg(dialog.inches(dialog.props.pageWidth || 0)).arg(dialog.inches(dialog.props.pageHeight || 0)) }
        Info { text: qsTr("Size") }
        Info { text: Qt.locale().formattedDataSize(dialog.props.bytes || 0) }
        Info { text: qsTr("PDF version") }
        Info { text: (dialog.props.version || "") + (dialog.props.linearized ? qsTr(", fast web view") : "") }
        Info { text: qsTr("Security") }
        Info { text: dialog.props.encrypted ? qsTr("Password or restrictions") : qsTr("None") }
        Info { text: qsTr("Created") }
        Info { text: dialog.props.created ? new Date(dialog.props.created).toLocaleString(Qt.locale(), Locale.ShortFormat) : "—" }
        Info { text: qsTr("Modified") }
        Info { text: dialog.props.modified ? new Date(dialog.props.modified).toLocaleString(Qt.locale(), Locale.ShortFormat) : "—" }
        Info { text: qsTr("Made with") }
        Info { text: [dialog.props.creator, dialog.props.producer].filter(x => x).join(" · ") || "—" }
    }
}
