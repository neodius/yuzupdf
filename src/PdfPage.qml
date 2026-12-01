import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Window

// One page: the rendered image, with the form fields, annotations, search
// hits, and the active tool layered on top. Coordinates going to the backend
// are normalized to the page, (0,0) at its top left.
Item {
    id: root
    property int pageIndex
    property real pageWidth
    readonly property size points: backend.generation >= 0 ? backend.pageSize(pageIndex) : Qt.size(612, 792)
    readonly property real pageHeight: pageWidth * points.height / Math.max(1, points.width)
    readonly property real scale: pageWidth / Math.max(1, points.width) // pixels per point
    readonly property bool dynamicXfa: backend.xfaKind === "dynamic"
    // On a dynamic XFA form, only its signature fields: PDFium handles the
    // rest, and a signature can move with the layout or get signed later.
    readonly property var fieldList: backend.generation >= 0 && visible
                                     && (!dynamicXfa || (backend.xfaRevision >= 0 && backend.signatures.length >= 0))
                                     ? backend.fields(pageIndex) : []
    readonly property var annotationList: backend.generation >= 0 && visible ? backend.annotations(pageIndex) : []
    readonly property var watermark: backend.generation >= 0 && visible ? backend.watermarkFrame(pageIndex) : ({})
    // What the frame is on: the selected annotation here, or the watermark.
    readonly property var selection: {
        const s = win.selected
        if (!s || s.page !== pageIndex) return null
        if (s.watermark) return watermark.w ? { box: Qt.rect(watermark.x, watermark.y, watermark.w, watermark.h),
                                                rotation: watermark.rotation, resizable: true, rotatable: true,
                                                keepAspect: true, watermark: true } : null
        for (const a of annotationList)
            if (a.index === s.index && a.movable)
                return { box: Qt.rect(a.box.x, a.box.y, a.box.w, a.box.h), rotation: a.rotation, resizable: a.resizable,
                         rotatable: a.rotatable, keepAspect: a.type === "stamp", index: a.index }
        return null
    }

    height: pageHeight

    function norm(x, y) { return Qt.point(Math.max(0, Math.min(1, x / pageWidth)), Math.max(0, Math.min(1, y / pageHeight))) }
    function normRect(r) { return Qt.rect(r.x / pageWidth, r.y / pageHeight, r.width / pageWidth, r.height / pageHeight) }

    // A new signature in the dragged box; without a box (Enter), 3 x 1
    // inch centered on the point.
    function placeStamp(x, y, w, h) {
        const sw = Math.min(w || 216 * scale, pageWidth), sh = Math.min(h || 72 * scale, pageHeight)
        const r = Qt.rect(Math.max(0, Math.min(pageWidth - sw, x - (w ? 0 : sw / 2))),
                          Math.max(0, Math.min(pageHeight - sh, y - (h ? 0 : sh / 2))), sw, sh)
        win.signAt({ page: pageIndex, rect: normRect(r) })
    }

    Item {
        id: paper
        width: root.pageWidth
        height: root.pageHeight
        anchors.horizontalCenter: parent.horizontalCenter

        Rectangle {
            anchors.fill: parent
            anchors.margins: -1
            color: "white"
            border.color: "#2c2c32"
        }

        Image {
            anchors.fill: parent
            // PDFium (dynamic XFA) may only be used from the GUI thread.
            asynchronous: !root.dynamicXfa
            cache: false
            retainWhileLoading: true
            fillMode: Image.Stretch
            source: !backend.loaded ? ""
                    : root.dynamicXfa ? "image://xfa/%1/%2/%3".arg(backend.xfaRevision).arg(root.pageIndex)
                                        .arg(Math.round(root.pageWidth * Screen.devicePixelRatio))
                    : "image://page/%1/%2/%3".arg(backend.generation).arg(root.pageIndex)
                      .arg(Math.round(root.pageWidth * Screen.devicePixelRatio))
        }

        // A dynamic XFA form takes the pointer itself: PDFium draws its
        // fields, and keys follow to it while one has the focus.
        MouseArea {
            anchors.fill: parent
            z: 5
            enabled: root.dynamicXfa && win.tool === "select"
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: backend.xfaCursor
            function send(kind, mouse) {
                backend.xfaMouse(root.pageIndex, kind, mouse.x / root.scale, mouse.y / root.scale, mouse.button, mouse.modifiers)
            }
            onPressed: function (mouse) {
                win.xfaPage = root.pageIndex
                send("press", mouse)
                win.focusXfa()
            }
            onReleased: function (mouse) { send("release", mouse) }
            onPositionChanged: function (mouse) { send("move", mouse) }
            onDoubleClicked: function (mouse) { send("double", mouse) }
        }

        // Clicking empty paper clears the selection.
        MouseArea {
            anchors.fill: parent
            enabled: win.tool === "select"
            onClicked: win.selected = null
        }

        // Search hits.
        Repeater {
            model: win.searchHits
            delegate: Rectangle {
                required property var modelData
                required property int index
                visible: modelData.page === root.pageIndex
                x: modelData.rect.x * root.pageWidth - 1
                y: modelData.rect.y * root.pageHeight - 1
                width: modelData.rect.w * root.pageWidth + 2
                height: modelData.rect.h * root.pageHeight + 2
                color: index === win.searchIndex ? Qt.alpha(theme.accent, 0.55) : Qt.alpha(theme.accent, 0.25)
                radius: Math.min(2, theme.radius)
            }
        }

        // The watermark, to select by clicking on it: its own shape, turned.
        Item {
            visible: root.watermark.w !== undefined && win.tool === "select"
            x: (root.watermark.x || 0) * root.pageWidth
            y: (root.watermark.y || 0) * root.pageHeight
            width: (root.watermark.w || 0) * root.pageWidth
            height: (root.watermark.h || 0) * root.pageHeight
            rotation: root.watermark.rotation || 0
            transformOrigin: Item.Center
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.color: theme.accent
                border.width: 1
                opacity: 0.6
                visible: wmHover.hovered && !(root.selection && root.selection.watermark)
            }
            HoverHandler { id: wmHover }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: win.selected = { page: root.pageIndex, watermark: true }
                onDoubleClicked: watermarkDialog.open()
            }
        }

        // Annotations, for selecting and deleting in the select tool.
        Repeater {
            model: root.annotationList
            delegate: Item {
                required property var modelData
                readonly property bool isSelected: win.selected !== null && win.selected.page === root.pageIndex
                                                   && win.selected.index === modelData.index
                x: modelData.rect.x * root.pageWidth - 2
                y: modelData.rect.y * root.pageHeight - 2
                width: Math.max(8, modelData.rect.w * root.pageWidth + 4)
                height: Math.max(8, modelData.rect.h * root.pageHeight + 4)
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    radius: Math.min(4, theme.radius)
                    border.width: 2
                    border.color: theme.accent
                    // The selected one gets the frame with handles instead.
                    visible: (parent.isSelected && root.selection === null) || (hover.hovered && win.tool === "select" && !parent.isSelected)
                    opacity: parent.isSelected ? 1 : 0.5
                }
                HoverHandler { id: hover; enabled: win.tool === "select" }
                MouseArea {
                    anchors.fill: parent
                    enabled: win.tool === "select"
                    cursorShape: Qt.PointingHandCursor
                    onClicked: win.selected = { page: root.pageIndex, index: modelData.index }
                    onDoubleClicked: if (modelData.type === "text" && modelData.contents.length > 0)
                                         win.toast(modelData.contents, false)
                }
                ToolTip.visible: hover.hovered && modelData.contents.length > 0
                ToolTip.delay: 300
                ToolTip.text: (modelData.author ? modelData.author + ": " : "") + modelData.contents
            }
        }

        // The frame for moving, resizing, and turning the selected object.
        SelectionFrame {
            anchors.fill: parent
            z: 8
            visible: root.selection !== null && win.tool === "select"
            enabled: visible
            pageWidth: root.pageWidth
            pageHeight: root.pageHeight
            box: root.selection ? root.selection.box : Qt.rect(0, 0, 0, 0)
            turn: root.selection ? root.selection.rotation : 0
            resizable: root.selection ? root.selection.resizable : false
            rotatable: root.selection ? root.selection.rotatable : false
            keepAspect: root.selection ? root.selection.keepAspect : false
            onCommitted: function (box, rotation) {
                const s = root.selection
                if (!s) return
                if (s.watermark) Qt.callLater(backend.transformWatermark, root.pageIndex, box, rotation)
                else Qt.callLater(backend.transformAnnotation, root.pageIndex, s.index, box, rotation)
            }
            onOpened: if (root.selection && root.selection.watermark) watermarkDialog.open()
        }

        // Form fields.
        Repeater {
            model: root.fieldList
            delegate: FormField {
                required property var modelData
                // Over the area that passes the pointer to PDFium.
                z: editing ? 10 : root.dynamicXfa ? 6 : 1
                field: modelData
                pageWidth: root.pageWidth
                pageHeight: root.pageHeight
                pixelsPerPoint: root.scale
            }
        }

        // The active tool.
        MouseArea {
            id: toolArea
            anchors.fill: parent
            enabled: win.tool !== "select"
            preventStealing: true
            cursorShape: win.tool === "note" ? Qt.PointingHandCursor : Qt.CrossCursor
            property point start
            property bool dragging: false
            property var stroke: []
            property point shapeEnd
            readonly property bool shaping: win.tool === "draw" && win.drawShape !== "pen"

            onPressed: function (mouse) {
                start = Qt.point(mouse.x, mouse.y)
                dragging = true
                if (shaping) {
                    shapeEnd = start
                    ink.update()
                } else if (win.tool === "draw") {
                    stroke = [Qt.point(mouse.x, mouse.y)]
                    ink.update()
                }
            }
            onPositionChanged: function (mouse) {
                if (!dragging) return
                if (shaping) {
                    shapeEnd = Qt.point(Math.max(0, Math.min(root.pageWidth, mouse.x)), Math.max(0, Math.min(root.pageHeight, mouse.y)))
                    ink.update()
                } else if (win.tool === "draw") {
                    stroke.push(Qt.point(mouse.x, mouse.y))
                    ink.update()
                } else {
                    band.x = Math.min(start.x, mouse.x)
                    band.y = Math.min(start.y, mouse.y)
                    band.width = Math.abs(mouse.x - start.x)
                    band.height = Math.abs(mouse.y - start.y)
                }
            }
            onReleased: function (mouse) {
                dragging = false
                const r = Qt.rect(Math.min(start.x, mouse.x), Math.min(start.y, mouse.y),
                                  Math.abs(mouse.x - start.x), Math.abs(mouse.y - start.y))
                band.width = 0
                band.height = 0
                const dragged = r.width > 8 && r.height > 6
                const page = root.pageIndex
                if (win.tool === "highlight") {
                    // A click highlights the word under it.
                    const hit = dragged ? r : Qt.rect(mouse.x - 2, mouse.y - 2, 4, 4)
                    Qt.callLater(backend.addHighlight, page, root.normRect(hit),
                                 win.highlightKind === "highlight" ? win.highlightColor : win.markColor, win.highlightKind)
                } else if (win.tool === "note") {
                    const at = root.norm(mouse.x, mouse.y)
                    const color = win.noteColor
                    textDialog.ask(qsTr("Add note"), "", true, function (text) { backend.addNote(page, at, text, color) })
                } else if (win.tool === "text") {
                    const box = dragged ? r : Qt.rect(mouse.x, mouse.y - 10 * root.scale, 220 * root.scale, 22 * root.scale)
                    const normalized = root.normRect(box)
                    const color = win.textColor, size = win.textSize
                    textDialog.ask(qsTr("Add text"), "", true, function (text) { backend.addFreeText(page, normalized, text, color, size) })
                } else if (shaping) {
                    const end = shapeEnd
                    shapeEnd = start
                    ink.update()
                    if (Math.hypot(end.x - start.x, end.y - start.y) > 6)
                        Qt.callLater(backend.addShape, page, win.drawShape, root.norm(start.x, start.y), root.norm(end.x, end.y),
                                     win.inkColor, win.inkWidth)
                    else
                        win.toast(qsTr("Drag to draw the shape."), false)
                } else if (win.tool === "draw") {
                    const points = stroke.map(p => root.norm(p.x, p.y))
                    stroke = []
                    ink.update()
                    if (points.length > 1) Qt.callLater(backend.addInk, page, [points], win.inkColor, win.inkWidth)
                } else if (win.tool === "sign") {
                    // A box at least half an inch wide and a quarter tall.
                    if (r.width >= 36 * root.scale && r.height >= 18 * root.scale)
                        root.placeStamp(r.x, r.y, r.width, r.height)
                    else
                        win.toast(qsTr("Drag out the box where the signature goes."), false)
                }
            }
        }

        // Rubber band for the box tools.
        Rectangle {
            id: band
            visible: toolArea.dragging && win.tool !== "draw" && width > 0
            color: win.tool === "highlight" ? Qt.alpha(win.highlightKind === "highlight" ? win.highlightColor : win.markColor, 0.35)
                                            : Qt.alpha(theme.accent, 0.12)
            border.color: theme.accent
            border.width: 1
            // The signature's look, previewed in the box as it's dragged.
            Image {
                anchors.fill: parent
                anchors.margins: 4
                visible: win.tool === "sign" && win.signLook !== "standard" && win.lookReady(win.signLook)
                fillMode: Image.PreserveAspectFit
                opacity: 0.6
                cache: false
                source: visible ? "image://signature/%1/%2".arg(win.signLook).arg(backend.looks.revision) : ""
            }
            Label {
                anchors.centerIn: parent
                visible: win.tool === "sign" && (win.signLook === "standard" || !win.lookReady(win.signLook))
                text: qsTr("Signature")
                color: Qt.darker(theme.accent, 1.6)
                font.pixelSize: Math.max(10, 13 * root.scale)
            }
        }

        // The stroke being drawn.
        Canvas {
            id: ink
            anchors.fill: parent
            visible: win.tool === "draw"
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                if (toolArea.shaping) {
                    const a = toolArea.start, b = toolArea.shapeEnd
                    if (!toolArea.dragging || (a.x === b.x && a.y === b.y)) return
                    ctx.strokeStyle = win.inkColor
                    ctx.lineWidth = Math.max(1, win.inkWidth * root.scale)
                    ctx.lineCap = "round"
                    ctx.beginPath()
                    const x = Math.min(a.x, b.x), y = Math.min(a.y, b.y), w = Math.abs(b.x - a.x), h = Math.abs(b.y - a.y)
                    if (win.drawShape === "rectangle") {
                        ctx.rect(x, y, w, h)
                    } else if (win.drawShape === "ellipse") {
                        ctx.ellipse(x, y, w, h)
                    } else {
                        ctx.moveTo(a.x, a.y)
                        ctx.lineTo(b.x, b.y)
                        if (win.drawShape === "arrow") {
                            const angle = Math.atan2(b.y - a.y, b.x - a.x), len = Math.max(8, 10 * root.scale)
                            ctx.moveTo(b.x - len * Math.cos(angle - 0.5), b.y - len * Math.sin(angle - 0.5))
                            ctx.lineTo(b.x, b.y)
                            ctx.lineTo(b.x - len * Math.cos(angle + 0.5), b.y - len * Math.sin(angle + 0.5))
                        }
                    }
                    ctx.stroke()
                    return
                }
                const s = toolArea.stroke
                if (s.length < 2) return
                ctx.strokeStyle = win.inkColor
                ctx.lineWidth = Math.max(1, win.inkWidth * root.scale)
                ctx.lineCap = "round"
                ctx.lineJoin = "round"
                ctx.beginPath()
                ctx.moveTo(s[0].x, s[0].y)
                for (let i = 1; i < s.length; ++i) ctx.lineTo(s[i].x, s[i].y)
                ctx.stroke()
            }
        }
    }
}
