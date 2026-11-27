import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    ColumnLayout {
        anchors.centerIn: parent
        spacing: 14
        width: Math.min(parent.width - 32, 460)

        Label {
            Layout.alignment: Qt.AlignHCenter
            text: "YuzuPDF"
            font.pixelSize: 30
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: "#9a9aa2"
            text: qsTr("View, fill, annotate, and sign PDFs with your CAC or PIV card.")
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 8
            highlighted: true
            text: qsTr("Open PDF…")
            onClicked: backend.chooseFile()
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            color: "#6a6a72"
            font.pixelSize: 12
            text: qsTr("Ctrl+O or Space, or drop a PDF here. Press ? for shortcuts.")
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            flat: true
            text: updater.updateAvailable ? qsTr("Updates are available") : qsTr("Check for updates")
            highlighted: updater.updateAvailable
            onClicked: updateDialog.open()
        }
    }
}
