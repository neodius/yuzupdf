import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Extracting pages to a new PDF, or splitting the document into several.
AppDialog {
    id: dialog
    width: Math.min(420, parent.width - 32)
    property string mode: "extract" // or "split"
    title: mode === "extract" ? qsTr("Extract pages") : qsTr("Split into several PDFs")
    readonly property string problem: mode === "extract" ? backend.pageRangeError(range.text) : ""

    function openFor(m) {
        mode = m
        range.text = String(win.currentPage + 1)
        every.value = 1
        open()
    }
    onOpened: if (mode === "extract") { range.forceActiveFocus(); range.selectAll() }

    ColumnLayout {
        width: parent.width
        spacing: 6
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#9a9aa2"
            text: dialog.mode === "extract" ? qsTr("The pages are saved as a new PDF; this document stays as it is.")
                                            : qsTr("Each part is saved as its own PDF in the folder you choose; this document stays as it is.")
        }
        RowLayout {
            visible: dialog.mode === "extract"
            Label { text: qsTr("Pages") }
            TextField { id: range; Layout.fillWidth: true; placeholderText: qsTr("like 1-3, 5, 8-z"); onAccepted: if (dialog.problem === "") dialog.accept() }
        }
        Label { visible: dialog.mode === "extract" && range.text.length > 0 && dialog.problem !== ""; text: dialog.problem; color: "#ff8a80"; font.pixelSize: 12 }
        RowLayout {
            visible: dialog.mode === "split"
            Label { text: qsTr("Every") }
            SpinBox { id: every; from: 1; to: Math.max(1, backend.pageCount); editable: true }
            Label { text: qsTr("pages, %n file(s)", "", Math.ceil(backend.pageCount / every.value)) }
        }
    }
    footer: DialogButtonBox {
        Button { text: qsTr("Cancel"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
        Button { text: dialog.mode === "extract" ? qsTr("Extract…") : qsTr("Split…"); highlighted: true
                 enabled: dialog.problem === ""; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
    onAccepted: mode === "extract" ? backend.chooseExtract(range.text) : backend.chooseSplit(every.value)
}
