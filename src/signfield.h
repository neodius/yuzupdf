#pragma once

#include "signer.h"

// Signs the empty signature field request.field with the picture at
// request.imagePath as its whole appearance, through Poppler's core API
// (poppler-qt6 draws pictures only into new fields). Kept apart from
// signer.cpp because NSS's macros clash with Poppler's core headers.
PdfOps::Result signFieldWithImage(const Signer::Request &request);
