import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Headers and footers, page numbers, and Bates numbers: text in six places
// around the margins, drawn into the pages.
AppDialog {
    id: dialog
    width: Math.min(620, parent.width - 32)
    title: bates ? (existing ? qsTr("Edit Bates numbering") : qsTr("Add Bates numbering"))
                 : (existing ? qsTr("Edit header & footer") : qsTr("Add header & footer"))
    property bool bates: false
    readonly property string kind: bates ? "bates" : "headerFooter"
    // The one on the document already, to update or remove.
    property var existing: null

    Settings {
        id: settings
        category: "headerFooter"
        property string topLeft: ""
        property string topCenter: ""
        property string topRight: ""
        property string bottomLeft: ""
        property string bottomCenter: "Page {page} of {pages}"
        property string bottomRight: ""
        property real fontSize: 10
        property string batesPrefix: ""
        property int batesStart: 1
        property int batesDigits: 6
    }

    function openFor(isBates) {
        bates = isBates
        open()
    }

    readonly property var slotNames: ["topLeft", "topCenter", "topRight", "bottomLeft", "bottomCenter", "bottomRight"]
    property var values: ({})

    onAboutToShow: {
        existing = backend.marks().find(m => m.kind === dialog.kind) || null
        const e = existing ? existing.settings : null
        const v = {}
        for (const n of slotNames) v[n] = e ? (e[n] || "") : bates ? "" : settings[n]
        if (bates && !e) v.bottomRight = "{bates}"
        values = v
        size.value = e ? e.fontSize : settings.fontSize
        prefix.text = e ? e.batesPrefix : settings.batesPrefix
        start.value = e ? e.batesStart : settings.batesStart
        digits.value = e ? e.batesDigits : settings.batesDigits
        startNumber.value = e ? e.startNumber : 1
        pages.text = e ? e.pages || "" : ""
    }

    function params() {
        const p = Object.assign({}, values)
        p.fontSize = size.value
        p.startNumber = startNumber.value
        p.batesPrefix = prefix.text
        p.batesStart = start.value
        p.batesDigits = digits.value
        p.pages = pages.text
        p.kind = kind
        if (existing) { p.color = existing.settings.color; p.margin = existing.settings.margin }
        return p
    }

    onAccepted: {
        if (!bates) for (const n of slotNames) settings[n] = values[n]
        settings.fontSize = size.value
        settings.batesPrefix = prefix.text
        settings.batesStart = start.value
        settings.batesDigits = digits.value
        // Emptying every box of an existing one removes it, as you'd expect.
        const empty = slotNames.every(n => (values[n] || "").trim().length === 0)
        if (empty && existing) backend.removeMarks(kind)
        else backend.addHeaderFooter(params())
    }

    component Slot: TextField {
        required property string name
        Layout.fillWidth: true
        text: dialog.values[name] || ""
        onTextEdited: { const v = Object.assign({}, dialog.values); v[name] = text; dialog.values = v }
        ToolTip.visible: activeFocus && text.indexOf("{") >= 0
        ToolTip.text: qsTr("Page 1 shows: %1").arg(backend.previewSlot(dialog.params(), text))
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Label { text: qsTr("Header"); color: "#9a9aa2"; font.pixelSize: 12 }
        RowLayout {
            Layout.fillWidth: true
            Slot { name: "topLeft"; placeholderText: qsTr("Left") }
            Slot { name: "topCenter"; placeholderText: qsTr("Center") }
            Slot { name: "topRight"; placeholderText: qsTr("Right") }
        }
        Label { text: qsTr("Footer"); color: "#9a9aa2"; font.pixelSize: 12 }
        RowLayout {
            Layout.fillWidth: true
            Slot { name: "bottomLeft"; placeholderText: qsTr("Left") }
            Slot { name: "bottomCenter"; placeholderText: qsTr("Center") }
            Slot { name: "bottomRight"; placeholderText: qsTr("Right") }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#7a7a82"
            font.pixelSize: 12
            text: qsTr("{page} page number · {pages} page count · {date} today · {file} file name · {bates} Bates number")
        }
        GridLayout {
            Layout.fillWidth: true
            columns: 4
            columnSpacing: 12
            Label { text: qsTr("Size") }
            SpinBox { id: size; from: 6; to: 36; editable: true }
            Label { text: qsTr("First page number") }
            SpinBox { id: startNumber; from: 0; to: 99999; editable: true }
            Label { text: qsTr("Bates prefix"); visible: dialog.bates }
            TextField { id: prefix; visible: dialog.bates; placeholderText: qsTr("e.g. SMITH-") }
            Label { text: qsTr("Bates start"); visible: dialog.bates }
            SpinBox { id: start; visible: dialog.bates; from: 0; to: 999999999; editable: true }
            Label { text: qsTr("Digits"); visible: dialog.bates }
            SpinBox { id: digits; visible: dialog.bates; from: 1; to: 12; editable: true }
            Label { text: qsTr("Pages") }
            TextField { id: pages; Layout.columnSpan: 3; Layout.fillWidth: true; placeholderText: qsTr("All, or like 2-z") }
        }
        Label {
            visible: dialog.existing !== null
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#7a7a82"
            font.pixelSize: 12
            text: dialog.existing ? (dialog.bates ? qsTr("This document has Bates numbers on %n page(s). Update replaces them; Remove takes them off.", "", dialog.existing.pages)
                                                  : qsTr("This document has a header and footer on %n page(s). Update replaces them; Remove takes them off; emptying every box and pressing Update does too.", "", dialog.existing.pages))
                                  : ""
        }
    }

    footer: DialogButtonBox {
        Button {
            visible: dialog.existing !== null
            text: qsTr("Remove")
            flat: true
            DialogButtonBox.buttonRole: DialogButtonBox.ResetRole
            onClicked: { dialog.close(); backend.removeMarks(dialog.kind) }
        }
        Button { text: qsTr("Cancel"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
        Button { text: dialog.existing ? qsTr("Update") : qsTr("Add"); highlighted: true; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
}
