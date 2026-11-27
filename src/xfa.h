#pragma once

// Adobe XFA forms. A static XFA form (most DoD and GSA forms) carries an
// ordinary AcroForm that yuzupdf fills like any other, plus Adobe's own copy
// of the data in the XFA "datasets" packet, which is what Acrobat shows. So
// after every edit the datasets are rewritten from the AcroForm values.
// Dynamic XFA forms have no AcroForm pages at all; see xfaengine.h.

#include <QByteArray>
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

// The datasets packet as XML, for tests and `yuzupdf info`.
QByteArray datasets(const QString &path, const QByteArray &password);

} // namespace Xfa
