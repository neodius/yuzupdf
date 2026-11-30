#pragma once

// Adobe XFA forms. A static XFA form (most DoD and GSA forms) carries an
// ordinary AcroForm that yuzupdf fills like any other, plus Adobe's own copy
// of the data in the XFA "datasets" packet, which is what Acrobat shows. So
// after every edit the datasets are rewritten from the AcroForm values.
// Dynamic XFA forms have no AcroForm pages at all; see xfaengine.h.

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QMarginsF>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include "pdfops.h"

namespace Xfa {

enum class Kind {
    None,    // no XFA
    Static,  // XFA with real AcroForm pages and fields ("XFA foreground")
    Dynamic, // pages are laid out from the XFA template at run time
};

Kind kind(const QString &path, const QByteArray &password);

// Writes the AcroForm values of `in` into its XFA datasets and drops the
// Reader usage-rights signature (UR3) that any edit breaks, as an
// incremental update to `out`. A document without XFA is copied unchanged.
PdfOps::Result syncStatic(const QString &in, const QString &out, const QByteArray &password);

// Drops the Reader usage-rights signature (UR3), which any edit breaks, as
// an incremental update; copies the file unchanged when there is none.
PdfOps::Result dropUsageRights(const QString &in, const QString &out, const QByteArray &password);

// Finishes a file PDFium saved: PDFium's XML writer puts a line break after
// every opening tag, values included (<Name>\nDoe</Name>), which strict
// readers keep as part of the value. Removes exactly that one line break
// from each value and drops the usage-rights signature, as one incremental
// update.
PdfOps::Result finishPdfiumSave(const QString &in, const QString &out, const QByteArray &password);

// A signature field in the template, by the name Acrobat gives the AcroForm
// field it signs into: the field's SOM path
// (form1[0].page1[0].Part1[0].userSig[0].userSig[0]). `size` is the field's
// size in points when the template fixes it, empty when the layout decides.
// `inset` is what the field's caption and margins take from its box,
// leaving the part the signature is drawn in. Fields the template hides
// are left out.
struct SignatureSlot {
    QString name;
    QSizeF size;
    QMarginsF inset;
};
QList<SignatureSlot> signatureFields(const QString &path, const QByteArray &password);

// Adds the empty AcroForm signature field Acrobat signs a dynamic form's
// signature field into: `name` (a SOM path) as a field hierarchy
// (form1[0] > page1[0] > ... > userSig[0]), its widget on `page`
// (zero-based, on the file's last page if it has fewer) at `rect`, in points
// from the page's top left. Also drops the usage-rights signature, as one
// incremental update to `out`.
PdfOps::Result addSignatureField(const QString &in, const QString &out, const QByteArray &password,
                                 const QString &name, int page, const QRectF &rect);

// The appearance of the signature field `name`, drawn by itself at `size`
// pixels on a transparent background, for showing a dynamic form's
// signature in its box. Null when the field has none.
QImage fieldAppearance(const QString &path, const QByteArray &password, const QString &name, const QSize &size);

// The datasets packet as XML, for tests and `yuzupdf info`.
QByteArray datasets(const QString &path, const QByteArray &password);

} // namespace Xfa
