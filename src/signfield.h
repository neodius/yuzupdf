#pragma once

#include "signer.h"

// Signs the empty signature field request.field with the picture at
// request.imagePath as its whole appearance, through Poppler's core API
// (poppler-qt6 draws pictures only into new fields). Kept apart from
// signer.cpp because NSS's macros clash with Poppler's core headers.
PdfOps::Result signFieldWithImage(const Signer::Request &request);

// Clears the signatures in the named signature fields as an incremental
// update, the way Acrobat's Clear Signature does: each field loses its
// signature and its signed look and can be signed again. Signatures made
// before stay intact, since their bytes are untouched; ones made after
// report a change after signing. With removeFields the fields go too.
// An empty list clears every signature in the document.
PdfOps::Result clearSignatures(const QString &in, const QString &out, const QByteArray &password,
                               const QStringList &names, bool removeFields, int *cleared = nullptr);
