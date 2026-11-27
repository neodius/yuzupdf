#pragma once

// Adobe XFA forms. A static XFA form (most DoD and GSA forms) carries an
// ordinary AcroForm that cacsign fills like any other, plus Adobe's own copy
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

// The datasets packet as XML, for tests and `cacsign info`.
QByteArray datasets(const QString &path, const QByteArray &password);

} // namespace Xfa
