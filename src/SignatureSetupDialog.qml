import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Make a signature's look once: type a name in a script font, draw it, or
// import a picture of it. YuzuPDF keeps it for every signature after.
AppDialog {
    id: dialog
    width: Math.min(560, parent.width - 32)
    title: qsTr("Your signature")

    readonly property var looks: ["typed", "drawn", "image"]
    readonly property string look: looks[tabs.currentIndex]
    property var pending: null   // a signature to place once this is set up
    property var strokes: []
    property var stroke: []
    property string inkColor: backend.looks.inkColor

    // look: typed, drawn, or image; target: where to sign afterwards.
    function openFor(look, target) {
        tabs.currentIndex = Math.max(0, looks.indexOf(look))
        pending = target || null
        strokes = []
        stroke = []
        nameField.text = backend.looks.typedName.length > 0 ? backend.looks.typedName : nameFromCard(backend.signerName)
        fontChoice.currentIndex = Math.max(0, backend.looks.fonts.indexOf(backend.looks.typedFont))
        inkColor = backend.looks.inkColor
        pad.requestPaint()
        open()
        if (tabs.currentIndex === 0)
            nameField.forceActiveFocus()
    }

    // DoD names come as DOE.JANE.Q.1234567890; a signature reads Jane Q. Doe.
    function nameFromCard(cn) {
        const parts = cn.split(".").filter(p => p.length > 0 && !/^\d+$/.test(p))
        if (parts.length < 2) return cn
        const cap = s => s.charAt(0).toUpperCase() + s.slice(1).toLowerCase()
        const last = cap(parts[0]), first = cap(parts[1])
        const middle = parts.length > 2 ? " " + parts[2].charAt(0).toUpperCase() + "." : ""
        return first + middle + " " + last
    }

    readonly property bool canUse: look === "typed" ? nameField.text.trim().length > 0
                                 : look === "drawn" ? strokes.length > 0 || win.lookReady("drawn")
                                 : win.lookReady("image")

    function use() {
        if (!canUse) return
        if (look === "typed") {
            backend.looks.setTyped(nameField.text, backend.looks.fonts[fontChoice.currentIndex], inkColor)
        } else if (look === "drawn" && strokes.length > 0) {
            if (!backend.looks.saveDrawing(strokes, 2.6, inkColor)) return
        }
        win.signLook = look
        const target = pending
        pending = null
        close()
        if (target) win.signAt(target)
    }

    onRejected: pending = null

    Connections {
        target: backend
        function onSignatureImagePicked(path) {
            if (dialog.visible) backend.looks.importImage(path, clearWhite.checked)
        }
    }

    component Preview: Rectangle {
        radius: Math.min(6, theme.radius)
        color: "white"
        border.color: "#3a3a42"
    }

    ColumnLayout {
        width: parent.width
        spacing: 12

        TabBar {
            id: tabs
            Layout.fillWidth: true
            TabButton { text: qsTr("Type") }
            TabButton { text: qsTr("Draw") }
            TabButton { text: qsTr("Image") }
            onCurrentIndexChanged: if (currentIndex === 0) nameField.forceActiveFocus()
        }

        StackLayout {
            Layout.fillWidth: true
            currentIndex: tabs.currentIndex

            // Type ----------------------------------------------------------
            ColumnLayout {
                spacing: 10
                TextField {
                    id: nameField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Your name")
                    onAccepted: dialog.use()
                }
                ButtonGroup { id: fontGroup }
                Repeater {
                    id: fontChoice
                    property int currentIndex: 0
                    model: backend.looks.fonts
                    delegate: Preview {
                        required property string modelData
                        required property int index
                        readonly property bool chosen: fontChoice.currentIndex === index
                        Layout.fillWidth: true
                        Layout.preferredHeight: 54
                        border.width: chosen ? 2 : 1
                        border.color: chosen ? theme.accent : "#3a3a42"
                        Label {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 14
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            text: nameField.text.trim().length > 0 ? nameField.text : qsTr("Your name")
                            font.family: modelData
                            font.pixelSize: 30
                            color: dialog.inkColor
                        }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: fontChoice.currentIndex = index }
                    }
                }
            }

            // Draw ----------------------------------------------------------
            ColumnLayout {
                spacing: 8
                Preview {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 170
                    // The saved drawing, until a new one is started.
                    Image {
                        anchors.fill: parent
                        anchors.margins: 12
                        fillMode: Image.PreserveAspectFit
                        visible: dialog.strokes.length === 0 && dialog.stroke.length === 0 && win.lookReady("drawn")
                        cache: false
                        source: visible ? "image://signature/drawn/%1".arg(backend.looks.revision) : ""
                        opacity: 0.85
                    }
                    Rectangle {
                        // The line to sign on.
                        x: 24; width: parent.width - 48; height: 1
                        y: parent.height * 0.72
                        color: "#c8c8d0"
                    }
                    Label {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 8
                        visible: dialog.strokes.length === 0 && dialog.stroke.length === 0
                        text: win.lookReady("drawn") ? qsTr("Draw here to replace it") : qsTr("Sign here with your mouse, touchpad, or pen")
                        color: "#8a8a92"
                        font.pixelSize: 12
                    }
                    Canvas {
                        id: pad
                        anchors.fill: parent
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            ctx.strokeStyle = dialog.inkColor
                            ctx.lineWidth = 2.6
                            ctx.lineCap = "round"
                            ctx.lineJoin = "round"
                            const all = dialog.strokes.concat(dialog.stroke.length > 1 ? [dialog.stroke] : [])
                            for (const s of all) {
                                ctx.beginPath()
                                ctx.moveTo(s[0].x, s[0].y)
                                for (let i = 1; i < s.length; ++i) ctx.lineTo(s[i].x, s[i].y)
                                ctx.stroke()
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            preventStealing: true
                            cursorShape: Qt.CrossCursor
                            onPressed: function (mouse) { dialog.stroke = [Qt.point(mouse.x, mouse.y)] }
                            onPositionChanged: function (mouse) {
                                const s = dialog.stroke
                                s.push(Qt.point(mouse.x, mouse.y))
                                dialog.stroke = s
                                pad.requestPaint()
                            }
                            onReleased: {
                                if (dialog.stroke.length > 1) dialog.strokes = dialog.strokes.concat([dialog.stroke])
                                dialog.stroke = []
                                pad.requestPaint()
                            }
                        }
                    }
                }
                RowLayout {
                    Button {
                        text: qsTr("Clear")
                        flat: true
                        enabled: dialog.strokes.length > 0
                        onClicked: { dialog.strokes = []; pad.requestPaint() }
                    }
                    Item { Layout.fillWidth: true }
                }
            }

            // Image ---------------------------------------------------------
            ColumnLayout {
                spacing: 8
                Preview {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 170
                    Image {
                        anchors.fill: parent
                        anchors.margins: 12
                        fillMode: Image.PreserveAspectFit
                        visible: win.lookReady("image")
                        cache: false
                        source: visible ? "image://signature/image/%1".arg(backend.looks.revision) : ""
                    }
                    Label {
                        anchors.centerIn: parent
                        width: parent.width - 32
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        visible: !win.lookReady("image")
                        text: qsTr("A photo or scan of your signature on white paper works well (PNG or JPEG).")
                        color: "#8a8a92"
                    }
                }
                RowLayout {
                    Button {
                        text: win.lookReady("image") ? qsTr("Choose another picture…") : qsTr("Choose picture…")
                        highlighted: !win.lookReady("image")
                        onClicked: backend.chooseSignatureImage()
                    }
                    CheckBox {
                        id: clearWhite
                        checked: true
                        text: qsTr("Make a white background transparent")
                    }
                }
            }
        }

        RowLayout {
            visible: dialog.look !== "image"
            spacing: 8
            Label { text: qsTr("Ink"); color: "#9a9aa2" }
            ColorSwatches {
                colors: ["#1F3A93", "#000000", "#1F4FD8"]
                current: dialog.inkColor
                onPicked: function (c) { dialog.inkColor = c; pad.requestPaint() }
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: "#8a8a92"
            text: win.signKind === "card"
                  ? qsTr("Card signatures show this beside the “Digitally signed by” details, and are still signed with your card and PIN.")
                  : qsTr("Plain signatures put just this on the page, with no card: a picture of your signature, not a digital one.")
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Forget")
            flat: true
            enabled: win.lookReady(dialog.look)
            DialogButtonBox.buttonRole: DialogButtonBox.ResetRole
            onClicked: {
                backend.looks.forget(dialog.look)
                if (dialog.look === "typed") nameField.text = ""
                dialog.strokes = []
                pad.requestPaint()
            }
        }
        Button {
            text: qsTr("Cancel")
            flat: true
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            text: dialog.pending ? qsTr("Use and sign") : qsTr("Use")
            highlighted: true
            enabled: dialog.canUse
            onClicked: dialog.use()
        }
    }
}
