import QtQuick
import QtQuick.Controls

// The selected object's frame: drag it to move, a corner to resize (Shift
// keeps the shape), the round handle above to rotate (Shift snaps to 15°).
// It follows the pointer while dragging and reports the result once, on
// release; the page then redraws with the object where it was put.
Item {
    id: frame
    // In the page item's pixels.
    property real pageWidth: 1
    property real pageHeight: 1
    // Where the object is: its unrotated box, normalized, and its rotation
    // in degrees clockwise.
    property rect box: Qt.rect(0, 0, 0, 0)
    property real turn: 0
    property bool resizable: true
    property bool rotatable: true
    property bool keepAspect: false
    signal committed(rect box, real rotation)
    signal opened()

    // The working shape, in pixels: middle, size, angle.
    property real cx: 0
    property real cy: 0
    property real w: 0
    property real h: 0
    property real angle: 0
    property bool dragging: false

    function reset() {
        if (dragging) return
        cx = (box.x + box.width / 2) * pageWidth
        cy = (box.y + box.height / 2) * pageHeight
        w = box.width * pageWidth
        h = box.height * pageHeight
        angle = turn
    }
    onBoxChanged: reset()
    onTurnChanged: reset()
    onPageWidthChanged: reset()
    onPageHeightChanged: reset()
    Component.onCompleted: reset()

    function commit() {
        dragging = false
        const r = Qt.rect((cx - w / 2) / pageWidth, (cy - h / 2) / pageHeight, w / pageWidth, h / pageHeight)
        const a = ((angle % 360) + 540) % 360 - 180
        if (Math.abs(r.x - box.x) < 1e-4 && Math.abs(r.y - box.y) < 1e-4 && Math.abs(r.width - box.width) < 1e-4
                && Math.abs(r.height - box.height) < 1e-4 && Math.abs(a - turn) < 0.05) {
            reset()
            return
        }
        committed(r, a)
    }

    // A point in the page's pixels, into the frame's own unrotated axes
    // around its middle.
    function local(px, py) {
        const t = -angle * Math.PI / 180, dx = px - cx, dy = py - cy
        return Qt.point(dx * Math.cos(t) - dy * Math.sin(t), dx * Math.sin(t) + dy * Math.cos(t))
    }
    function global(lx, ly) {
        const t = angle * Math.PI / 180
        return Qt.point(cx + lx * Math.cos(t) - ly * Math.sin(t), cy + lx * Math.sin(t) + ly * Math.cos(t))
    }

    // The outline and handles turn with the object.
    Item {
        id: shape
        x: frame.cx - frame.w / 2
        y: frame.cy - frame.h / 2
        width: frame.w
        height: frame.h
        rotation: frame.angle
        transformOrigin: Item.Center

        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            color: Qt.alpha(theme.accent, frame.dragging ? 0.10 : 0.05)
            border.color: theme.accent
            border.width: 1.5
            radius: 2
        }

        // Move: drag anywhere inside.
        MouseArea {
            anchors.fill: parent
            anchors.margins: -3
            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.SizeAllCursor
            preventStealing: true
            property point last
            onPressed: function (mouse) {
                last = mapToItem(frame, mouse.x, mouse.y)
                frame.dragging = true
            }
            onPositionChanged: function (mouse) {
                const p = mapToItem(frame, mouse.x, mouse.y)
                frame.cx = Math.max(0, Math.min(frame.pageWidth, frame.cx + p.x - last.x))
                frame.cy = Math.max(0, Math.min(frame.pageHeight, frame.cy + p.y - last.y))
                last = p
            }
            onReleased: frame.commit()
            onCanceled: { frame.dragging = false; frame.reset() }
            onDoubleClicked: frame.opened()
        }

        // Resize: the corners; the opposite one stays put.
        Repeater {
            model: frame.resizable ? [[-1, -1], [1, -1], [1, 1], [-1, 1]] : []
            delegate: Rectangle {
                required property var modelData
                readonly property int sx: modelData[0]
                readonly property int sy: modelData[1]
                width: 11; height: 11; radius: 2
                x: (sx < 0 ? 0 : shape.width) - width / 2
                y: (sy < 0 ? 0 : shape.height) - height / 2
                color: "white"
                border.color: theme.accent
                border.width: 1.5
                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -5
                    preventStealing: true
                    // Diagonal arrows that match the corner as turned.
                    cursorShape: (sx * sy > 0) === (Math.abs(((frame.angle % 180) + 180) % 180 - 90) > 45)
                                 ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                    property point anchor // the opposite corner, in the frame's axes
                    property real ratio: 1
                    onPressed: {
                        anchor = Qt.point(-sx * frame.w / 2, -sy * frame.h / 2)
                        ratio = frame.w / Math.max(1, frame.h)
                        frame.dragging = true
                    }
                    onPositionChanged: function (mouse) {
                        const p = mapToItem(frame, mouse.x, mouse.y)
                        // The new corner, in the axes before this drag moved
                        // the middle: anchor stays fixed in the page.
                        const fixed = frame.global(anchor.x, anchor.y)
                        const t = -frame.angle * Math.PI / 180
                        const dx = p.x - fixed.x, dy = p.y - fixed.y
                        let lx = (dx * Math.cos(t) - dy * Math.sin(t)) * sx
                        let ly = (dx * Math.sin(t) + dy * Math.cos(t)) * sy
                        if (frame.keepAspect || (mouse.modifiers & Qt.ShiftModifier)) {
                            // Same shape: as far along the corner's diagonal
                            // as the pointer has gone.
                            const k = (lx * ratio + ly) / (ratio * ratio + 1)
                            ly = Math.max(8 / Math.min(1, ratio), k)
                            lx = ly * ratio
                        } else {
                            lx = Math.max(8, lx)
                            ly = Math.max(8, ly)
                        }
                        frame.w = lx
                        frame.h = ly
                        // The middle is halfway from the fixed corner.
                        const r = frame.angle * Math.PI / 180
                        const hx = sx * lx / 2, hy = sy * ly / 2
                        frame.cx = fixed.x + hx * Math.cos(r) - hy * Math.sin(r)
                        frame.cy = fixed.y + hx * Math.sin(r) + hy * Math.cos(r)
                        anchor = Qt.point(-sx * lx / 2, -sy * ly / 2)
                    }
                    onReleased: frame.commit()
                    onCanceled: { frame.dragging = false; frame.reset() }
                }
            }
        }

        // Rotate: the round handle above the top edge.
        Rectangle {
            visible: frame.rotatable
            x: shape.width / 2 - 0.5
            y: -24
            width: 1
            height: 21
            color: theme.accent
        }
        Rectangle {
            visible: frame.rotatable
            width: 13; height: 13; radius: 6.5
            x: shape.width / 2 - width / 2
            y: -30
            color: "white"
            border.color: theme.accent
            border.width: 1.5
            MouseArea {
                anchors.fill: parent
                anchors.margins: -5
                preventStealing: true
                cursorShape: Qt.CrossCursor
                onPressed: frame.dragging = true
                onPositionChanged: function (mouse) {
                    const p = mapToItem(frame, mouse.x, mouse.y)
                    let a = Math.atan2(p.y - frame.cy, p.x - frame.cx) * 180 / Math.PI + 90
                    if (mouse.modifiers & Qt.ShiftModifier) a = Math.round(a / 15) * 15
                    else if (Math.abs(a - Math.round(a / 90) * 90) < 3) a = Math.round(a / 90) * 90 // a gentle pull to square
                    frame.angle = a
                }
                onReleased: frame.commit()
                onCanceled: { frame.dragging = false; frame.reset() }
            }
            ToolTip.visible: frame.dragging && frame.rotatable
            ToolTip.text: Math.round((((frame.angle % 360) + 540) % 360) - 180) + "°"
        }
    }
}
