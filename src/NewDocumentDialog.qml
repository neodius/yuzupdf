import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A new PDF: blank pages of a paper size, pages from pictures, or several
// PDFs combined. Opens untitled; saving asks where it goes.
AppDialog {
    id: dialog
    width: Math.min(480, parent.width - 32)
    title: qsTr("New PDF")
    readonly property var papers: backend.tools.papers
    readonly property var paperLabels: ({
        letter: qsTr("Letter (8.5 × 11 in)"), legal: qsTr("Legal (8.5 × 14 in)"), tabloid: qsTr("Tabloid (11 × 17 in)"),
        executive: qsTr("Executive (7.25 × 10.5 in)"), a3: qsTr("A3 (297 × 420 mm)"), a4: qsTr("A4 (210 × 297 mm)"),
        a5: qsTr("A5 (148 × 210 mm)") })

    Settings {
        id: settings
        category: "newDocument"
        property string paper: ""
        property bool landscape: false
        property int pages: 1
    }

    function paperName() { return papers[paper.currentIndex].name }

    onOpened: {
        const wanted = settings.paper || backend.tools.defaultPaper
        paper.currentIndex = Math.max(0, papers.findIndex(p => p.name === wanted))
        landscape.checked = settings.landscape
        pages.value = settings.pages
    }

    function remember() {
        settings.paper = paperName()
        settings.landscape = landscape.checked
        settings.pages = pages.value
    }

    ColumnLayout {
        width: parent.width
        spacing: 10

        Label { text: qsTr("Blank pages"); font.weight: Font.DemiBold }
        GridLayout {
            columns: 2
            columnSpacing: 12
            rowSpacing: 4
            Layout.fillWidth: true
            Label { text: qsTr("Paper") }
            ComboBox {
                id: paper
                Layout.fillWidth: true
                model: dialog.papers.map(p => dialog.paperLabels[p.name] || p.name)
            }
            Label { text: qsTr("Orientation") }
            RowLayout {
                RadioButton { text: qsTr("Portrait"); checked: !landscape.checked }
                RadioButton { id: landscape; text: qsTr("Landscape") }
            }
            Label { text: qsTr("Pages") }
            SpinBox { id: pages; from: 1; to: 2000; editable: true }
        }
        Button {
            Layout.alignment: Qt.AlignRight
            highlighted: true
            text: qsTr("Create")
            onClicked: {
                dialog.remember()
                dialog.close()
                win.guarded(function () { backend.newBlank(dialog.paperName(), landscape.checked, pages.value) })
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: "#34343c" }

        Label { text: qsTr("From files"); font.weight: Font.DemiBold }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#9a9aa2"
            font.pixelSize: 12
            text: qsTr("Pictures go one to a page, on the paper above (or pages their own size); PDFs are joined in the order you pick them.")
        }
        RowLayout {
            Layout.fillWidth: true
            CheckBox { id: ownSize; text: qsTr("Pictures at their own size") }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            Button {
                text: qsTr("From pictures…")
                onClicked: {
                    dialog.remember()
                    dialog.close()
                    const p = ownSize.checked ? "fit" : dialog.paperName()
                    win.guarded(function () { backend.chooseImagesForNew(p) })
                }
            }
            Button {
                text: qsTr("Combine PDFs…")
                onClicked: { dialog.close(); win.guarded(backend.chooseCombine) }
            }
        }
    }
    footer: DialogButtonBox {
        Button { text: qsTr("Cancel"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
    }
}
