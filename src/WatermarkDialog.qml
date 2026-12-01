import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Text across the pages, drawn into them (not a comment that can be
// deleted). When the document has one already, it opens with that one's
// settings, to update or remove.
AppDialog {
    id: dialog
    width: Math.min(460, parent.width - 32)
    title: existing ? qsTr("Edit watermark") : qsTr("Add watermark")
    property var existing: null // {kind, settings, pages}
    property real customAngle: NaN

    Settings {
        id: settings
        category: "watermark"
        property string text: "CONFIDENTIAL"
        property string color: "#E5484D"
        property real opacity: 0.25
        property real angle: 45
        property bool behind: false
    }

    onAboutToShow: {
        existing = backend.marks().find(m => m.kind === "watermark") || null
        const s = existing ? existing.settings : settings
        markText.text = s.text
        swatches.current = s.color
        opacitySlider.value = s.opacity
        // An angle it was turned to by hand stays a choice of its own.
        const a = Number(s.angle)
        customAngle = [0, 45, 90].indexOf(a) >= 0 ? NaN : a
        angle.currentIndex = [0, 45, 90].indexOf(a) >= 0 ? [0, 45, 90].indexOf(a) : 3
        behind.checked = s.behind === true || s.behind === "true"
        pages.text = existing ? existing.settings.pages || "" : ""
    }
    onOpened: {
        markText.forceActiveFocus()
        markText.selectAll()
    }
    onAccepted: {
        settings.text = markText.text
        settings.color = swatches.current
        settings.opacity = opacitySlider.value
        const chosenAngle = angle.currentIndex < 3 ? [0, 45, 90][angle.currentIndex] : customAngle
        if (angle.currentIndex < 3) settings.angle = chosenAngle
        settings.behind = behind.checked
        const params = { text: markText.text, color: swatches.current, opacity: opacitySlider.value,
                         angle: chosenAngle, behind: behind.checked, pages: pages.text }
        // Where it was dragged and how big it was made stay, unless the
        // angle changed here.
        if (existing && Number(existing.settings.angle) === params.angle) {
            params.fontSize = existing.settings.fontSize
            params.offsetX = existing.settings.offsetX
            params.offsetY = existing.settings.offsetY
        } else if (existing) {
            params.offsetX = existing.settings.offsetX
            params.offsetY = existing.settings.offsetY
        }
        backend.addWatermark(params)
    }

    GridLayout {
        width: parent.width
        columns: 2
        columnSpacing: 12
        rowSpacing: 6
        Label { text: qsTr("Text") }
        TextField { id: markText; Layout.fillWidth: true; onAccepted: dialog.accept() }
        Label { text: qsTr("Color") }
        ColorSwatches { id: swatches; colors: ["#E5484D", "#1F4FD8", "#2F9E44", "#000000", "#8A8A8A"]; onPicked: function (c) { current = c } }
        Label { text: qsTr("Opacity") }
        RowLayout {
            Slider { id: opacitySlider; from: 0.05; to: 1; Layout.fillWidth: true }
            Label { text: Math.round(opacitySlider.value * 100) + "%"; Layout.preferredWidth: 40 }
        }
        Label { text: qsTr("Angle") }
        ComboBox { id: angle; Layout.fillWidth: true; model: [qsTr("Across"), qsTr("Diagonal"), qsTr("Up the side")]
                   .concat(isNaN(dialog.customAngle) ? [] : [qsTr("As turned (%1°)").arg(Math.round(dialog.customAngle))]) }
        Label { text: qsTr("Pages") }
        TextField { id: pages; Layout.fillWidth: true; placeholderText: qsTr("All, or like 1-3, 5") }
        Item { width: 1 }
        CheckBox { id: behind; text: qsTr("Behind the page's content") }
        Label {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#7a7a82"
            font.pixelSize: 12
            text: dialog.existing
                  ? qsTr("This document has a watermark on %n page(s). Update replaces it; Remove takes it off.", "", dialog.existing.pages)
                  : behind.checked ? qsTr("Behind the content, it won't show on pages with a solid background.")
                  : ""
            visible: text.length > 0
        }
    }

    footer: DialogButtonBox {
        Button {
            visible: dialog.existing !== null
            text: qsTr("Remove")
            flat: true
            DialogButtonBox.buttonRole: DialogButtonBox.ResetRole
            onClicked: { dialog.close(); backend.removeMarks("watermark") }
        }
        Button { text: qsTr("Cancel"); flat: true; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
        Button { text: dialog.existing ? qsTr("Update") : qsTr("Add"); highlighted: true
                 enabled: markText.text.trim().length > 0; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
}
