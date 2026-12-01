import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What this build has against what's out now, and the button that runs
// bin/update in a terminal.
AppDialog {
    id: dialog
    width: Math.min(560, parent.width - 32)
    title: qsTr("Updates")

    onOpened: updater.check(false)

    ColumnLayout {
        width: parent.width
        spacing: 10

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#b8b8c0"
            text: updater.checking ? qsTr("Checking…")
                  : updater.restartNeeded && !updater.updateAvailable ? qsTr("A new build of YuzuPDF is installed. Restart to use it; this window is still the old one.")
                  : updater.restartNeeded ? qsTr("A new build of YuzuPDF is installed (restart to use it), and there's more to update.")
                  : updater.updateAvailable ? qsTr("Updates are available. Updating rebuilds YuzuPDF from %1, runs its tests, and installs it; a terminal opens and asks for your password at the end.").arg(updater.sourceDir)
                  : qsTr("YuzuPDF is up to date.")
        }

        Repeater {
            model: updater.items
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 10
                Rectangle {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 6
                    width: 9; height: 9; radius: 4.5
                    color: modelData.stale ? theme.accent : "#4caf50"
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        text: modelData.stale && modelData.current.length > 0 && modelData.current !== modelData.built
                              ? qsTr("%1: %2 → %3").arg(modelData.name).arg(modelData.built).arg(modelData.current)
                              : qsTr("%1: %2").arg(modelData.name).arg(modelData.built)
                        font.weight: Font.Medium
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: modelData.note
                        color: "#9a9aa2"
                        font.pixelSize: 12
                    }
                }
            }
        }

        Label {
            visible: updater.checkedAt.length > 0 && !updater.checking
            text: qsTr("Last checked %1").arg(updater.checkedAt)
            color: "#6a6a72"
            font.pixelSize: 11
        }
        Label {
            visible: !updater.sourceAvailable
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#ff8a80"
            text: qsTr("The source checkout isn't at %1, so there's nothing to update from. Clone github.com/neodius/yuzupdf there.").arg(updater.sourceDir)
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Close")
            flat: true
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            text: qsTr("Check again")
            flat: true
            enabled: !updater.checking
            onClicked: updater.check(false)
        }
        Button {
            // Rebuilding is useful even when nothing is new (say, after
            // changing the source), so the button is always there.
            visible: !updater.restartNeeded || updater.updateAvailable
            text: updater.updateAvailable ? qsTr("Update now") : qsTr("Rebuild")
            highlighted: updater.updateAvailable && !updater.restartNeeded
            enabled: updater.sourceAvailable && !updater.checking
            onClicked: if (updater.runUpdate()) dialog.close()
        }
        Button {
            visible: updater.restartNeeded
            text: qsTr("Restart")
            highlighted: true
            onClicked: { dialog.close(); win.restartApp() }
        }
    }
}
