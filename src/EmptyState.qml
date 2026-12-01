import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The start page, in the window's working area under the top bar.
Rectangle {
    color: "#1b1b1f"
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
            text: qsTr("Create, view, fill, edit, and digitally sign PDFs.")
        }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 8
            spacing: 8
            Button { highlighted: true; text: qsTr("Open PDF…"); onClicked: backend.chooseFile() }
            Button { text: qsTr("New PDF…"); onClicked: newDialog.open() }
            Button { text: qsTr("Combine…"); onClicked: backend.chooseCombine() }
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            color: "#6a6a72"
            font.pixelSize: 12
            text: qsTr("Ctrl+O or Space, Ctrl+N for a new one, or drop a PDF here. Press ? for shortcuts.")
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            flat: true
            text: updater.restartNeeded ? qsTr("Restart to finish updating")
                  : updater.updateAvailable ? qsTr("Updates are available") : qsTr("Check for updates")
            highlighted: updater.updateAvailable || updater.restartNeeded
            onClicked: updateDialog.open()
        }
    }
}
