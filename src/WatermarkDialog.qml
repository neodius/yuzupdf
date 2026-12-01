import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Text across the pages, drawn into them (not a comment that can be
// deleted).
AppDialog {
    id: dialog
    width: Math.min(460, parent.width - 32)
    title: qsTr("Watermark")
    standardButtons: Dialog.Ok | Dialog.Cancel

    Settings {
        id: settings
        category: "watermark"
        property string text: "CONFIDENTIAL"
        property string color: "#E5484D"
        property real opacity: 0.25
        property real angle: 45
        property bool behind: false
    }

    onOpened: {
        text.text = settings.text
        swatches.current = settings.color
        opacitySlider.value = settings.opacity
        angle.currentIndex = [0, 45, 90].indexOf(settings.angle) >= 0 ? [0, 45, 90].indexOf(settings.angle) : 1
        behind.checked = settings.behind
        pages.text = ""
        text.forceActiveFocus()
        text.selectAll()
    }
    onAccepted: {
        settings.text = text.text
        settings.color = swatches.current
        settings.opacity = opacitySlider.value
        settings.angle = [0, 45, 90][angle.currentIndex]
        settings.behind = behind.checked
        backend.addWatermark({ text: text.text, color: swatches.current, opacity: opacitySlider.value,
                               angle: settings.angle, behind: behind.checked, pages: pages.text })
    }

    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 12
        rowSpacing: 6
        Label { text: qsTr("Text") }
        TextField { id: text; Layout.fillWidth: true; onAccepted: dialog.accept() }
        Label { text: qsTr("Color") }
        ColorSwatches { id: swatches; colors: ["#E5484D", "#1F4FD8", "#2F9E44", "#000000", "#8A8A8A"]; onPicked: function (c) { current = c } }
        Label { text: qsTr("Opacity") }
        RowLayout {
            Slider { id: opacitySlider; from: 0.05; to: 1; Layout.fillWidth: true }
            Label { text: Math.round(opacitySlider.value * 100) + "%"; Layout.preferredWidth: 40 }
        }
        Label { text: qsTr("Angle") }
        ComboBox { id: angle; Layout.fillWidth: true; model: [qsTr("Across"), qsTr("Diagonal"), qsTr("Up the side")] }
        Label { text: qsTr("Pages") }
        TextField { id: pages; Layout.fillWidth: true; placeholderText: qsTr("All, or like 1-3, 5") }
        Item { width: 1 }
        CheckBox { id: behind; text: qsTr("Behind the page's content") }
    }
}
