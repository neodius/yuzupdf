import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The document: pages stacked vertically, fit to the width at zoom 1.
ListView {
    id: view
    clip: true
    spacing: 18
    topMargin: 18
    bottomMargin: 18
    model: backend.loaded ? backend.pageCount : 0
    boundsBehavior: Flickable.StopAtBounds
    flickableDirection: Flickable.HorizontalAndVerticalFlick
    contentWidth: Math.max(width, pageWidth + 48)
    reuseItems: false
    cacheBuffer: 1600
    focus: true

    readonly property real fitWidth: Math.max(200, Math.min(width - 48, 1100))
    readonly property real pageWidth: fitWidth * win.zoom
    readonly property int currentPage: {
        const i = indexAt(contentX + width / 2, contentY + height / 3)
        return i < 0 ? (contentY <= 0 ? 0 : Math.max(0, count - 1)) : i
    }

    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
    ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }

    Rectangle { z: -1; anchors.fill: parent; color: "#1b1b1f"; parent: view }

    function setZoom(z) {
        // Keep the same spot of the document under the middle of the view.
        const before = (contentY + height / 2) / Math.max(1, contentHeight)
        win.zoom = Math.max(0.25, Math.min(5, z))
        Qt.callLater(function () {
            contentY = Math.max(0, before * contentHeight - height / 2)
            returnToBounds()
        })
    }
    function zoomBy(f) { setZoom(win.zoom * f) }
    // The whole current page in view.
    function fitPage() {
        const size = backend.pageSize(currentPage)
        const heightAtFit = fitWidth * size.height / Math.max(1, size.width)
        setZoom(Math.min(1, (height - topMargin - bottomMargin) / Math.max(1, heightAtFit)))
        Qt.callLater(showPage, currentPage)
    }
    function scrollBy(dy) {
        contentY = Math.max(-topMargin, Math.min(contentY + dy, contentHeight - height + bottomMargin))
    }
    function showPage(i) {
        if (i < 0 || i >= count) return
        positionViewAtIndex(i, ListView.Beginning)
    }
    function showRect(page, rect) {
        positionViewAtIndex(page, ListView.Beginning)
        const item = itemAtIndex(page)
        if (item) {
            contentY = Math.max(-topMargin, item.y + rect.y * item.pageHeight - height / 3)
            returnToBounds()
        }
    }
    // Scrolls only as far as needed to bring a rect of a page into view.
    function ensureVisible(page, rect) {
        let item = itemAtIndex(page)
        if (!item) { positionViewAtIndex(page, ListView.Beginning); item = itemAtIndex(page) }
        if (!item) return
        const top = item.y + rect.y * item.pageHeight - 24
        const bottom = item.y + (rect.y + rect.h) * item.pageHeight + 24
        if (top < contentY) contentY = top
        else if (bottom > contentY + height) contentY = Math.min(top, bottom - height)
        returnToBounds()
    }

    function placeStampInMiddle() {
        const item = itemAtIndex(currentPage)
        if (!item) return
        // The middle of the part of the page that is on screen.
        const top = Math.max(0, contentY - item.y), bottom = Math.min(item.pageHeight, contentY + height - item.y)
        item.placeStamp(item.pageWidth / 2, (top + bottom) / 2)
    }

    WheelHandler {
        acceptedModifiers: Qt.ControlModifier
        onWheel: function (event) { view.zoomBy(event.angleDelta.y > 0 ? 1.1 : 1 / 1.1) }
    }

    delegate: PdfPage {
        required property int index
        pageIndex: index
        width: view.contentWidth
        pageWidth: view.pageWidth
    }
}
