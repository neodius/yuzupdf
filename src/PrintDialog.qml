import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Print through CUPS.
AppDialog {
    id: dialog
    width: Math.min(420, parent.width - 32)
    title: qsTr("Print")
    property var printers: []

    Settings { id: settings; category: "print"; property string printer: ""; property bool twoSided: false }

    onOpened: {
        printers = backend.printers()
        let i = printers.findIndex(p => p.name === settings.printer)
        if (i < 0) i = printers.findIndex(p => p.default)
        printer.currentIndex = Math.max(0, i)
        copies.value = 1
        pages.text = ""
        twoSided.checked = settings.twoSided
    }

    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 12
        Label { text: qsTr("Printer") }
        ComboBox { id: printer; Layout.fillWidth: true; model: dialog.printers.map(p => p.name); enabled: dialog.printers.length > 0 }
        Label { text: qsTr("Copies") }
        SpinBox { id: copies; from: 1; to: 999; editable: true }
        Label { text: qsTr("Pages") }
        TextField { id: pages; Layout.fillWidth: true; placeholderText: qsTr("All, or like 1-3, 5") }
        Item { width: 1 }
        CheckBox { id: twoSided; text: qsTr("Both sides of the paper") }
        Label {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            visible: dialog.printers.length === 0
            wrapMode: Text.Wrap
            color: "#ff8a80"
            text: backend.tools.print ? qsTr("No printers are set up. Add one in your system's printer settings (CUPS).")
                                      : qsTr("Printing needs CUPS. Install the cups package and add a printer.")
        }
    }
    footer: DialogButtonBox {
        Button { text: qsTr("Cancel"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
        Button { text: qsTr("Print"); highlighted: true; enabled: dialog.printers.length > 0; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
    onAccepted: {
        settings.printer = printer.currentText
        settings.twoSided = twoSided.checked
        backend.print({ printer: printer.currentText, copies: copies.value, pages: pages.text, twoSided: twoSided.checked })
    }
}
