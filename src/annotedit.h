#pragma once

// Moving, resizing, and rotating annotations after they're placed, through
// Poppler's core API. PDF annotations have no rotation of their own, so a
// rotated one keeps its appearance (drawn at its unrotated size) with a
// /Matrix that turns it, inside a /Rect that holds the turned shape, which
// is how Acrobat rotates stamps and what every reader draws. The
// unrotated box and the angle are kept in /YuzuPDFBox and /YuzuPDFRotate,
// so the next edit starts from the shape as placed.

#include <QHash>
#include <QRectF>
#include <QString>

#include "pdfops.h"

namespace AnnotEdit {

struct Extra {
    double rotation = 0; // degrees, clockwise as shown
    QRectF box;          // unrotated, normalized to the page as shown
};

// By the annotations' unique names (/NM), on one page (zero-based).
QHash<QString, Extra> extras(const QString &path, const QByteArray &password, int page);

// Gives every annotation on `page` that could be moved a unique name
// (/NM) if it has none or shares one, writing `out` only if anything
// changed (`*changed`). Done through Poppler's core API, which can keep a
// renamed text box's appearance held while it saves: without that, Poppler
// 26.10 crashes subsetting the box's font (see holdTextBoxAppearance).
PdfOps::Result nameUnnamed(const QString &in, const QString &out, const QByteArray &password, int page, bool *changed);

// Gives the annotation named `name` on `page` the unrotated box (normalized
// to the page as shown) and rotation (degrees clockwise), redrawing it.
// Pictures (stamps) keep their image, stretched to the box.
PdfOps::Result place(const QString &in, const QString &out, const QByteArray &password, int page, const QString &name,
                     const QRectF &box, double rotation);

} // namespace AnnotEdit
