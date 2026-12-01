import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Who made YuzuPDF, which version this is, and what it's built on.
AppDialog {
    id: dialog
    width: Math.min(440, parent.width - 32)

    ColumnLayout {
        width: dialog.availableWidth
        spacing: 6

        Image {
            Layout.alignment: Qt.AlignHCenter
            source: "qrc:/icons/yuzu.svg"
            sourceSize: Qt.size(64, 64)
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            text: "YuzuPDF"
            font.pixelSize: 24
            font.weight: Font.DemiBold
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            color: "#9a9aa2"
            text: qsTr("Create, view, fill, edit, and digitally sign PDFs.")
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 8
            text: qsTr("Made by David Taggart")
            font.weight: Font.Medium
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            text: "<a href=\"https://github.com/neodius/yuzupdf\" style=\"color: %1; text-decoration: none\">github.com/neodius/yuzupdf</a>".arg(theme.accent)
            textFormat: Text.RichText
            onLinkActivated: function (link) { Qt.openUrlExternally(link) }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            color: "#9a9aa2"
            font.pixelSize: 12
            text: qsTr("Copyright © 2026 David Taggart · MIT License")
        }

        Rectangle { Layout.fillWidth: true; Layout.topMargin: 8; Layout.bottomMargin: 4; height: 1; color: "#34343c" }

        // YuzuPDF 0.4.0 (commit), PDFium, and the libraries it was built with.
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: "#b8b8c0"
            font.pixelSize: 12
            text: updater.versionText
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: "#6a6a72"
            font.pixelSize: 11
            text: qsTr("Built on Qt, Poppler, PDFium, qpdf, and NSS. Signature fonts: Dancing Script, Great Vibes, and Caveat (SIL Open Font License).")
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Updates…")
            flat: true
            onClicked: { dialog.close(); updateDialog.open() }
        }
        Button { text: qsTr("Close"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
    }
}
