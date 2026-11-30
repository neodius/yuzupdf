#pragma once

// CAC/PIV signing. Poppler signs through NSS, and NSS reaches the card through
// OpenSC's PKCS#11 module. yuzupdf keeps its own NSS database (in
// ~/.local/share/yuzupdf/nssdb) with OpenSC and the system trust store
// registered, so it never touches Firefox's or Chromium's.

#include <QDateTime>
#include <QList>
#include <QRectF>
#include <QString>

#include "pdfops.h"

namespace Signer {

struct Certificate {
    QString nickname;    // NSS nickname, "TOKEN LABEL:Certificate label"
    QString commonName;  // DOE.JOHN.Q.1234567890
    QString purpose;     // "Certificate for Digital Signature"
    QString issuer;      // DOD ID CA-70
    QString email;
    QDateTime validFrom, validTo;
    bool signing = false;  // has the digitalSignature or nonRepudiation key usage
    bool onCard = false;
    bool expired() const { return validTo.isValid() && validTo < QDateTime::currentDateTime(); }
};

struct CardStatus {
    // no-tool, no-service, no-reader, no-card, ready, error
    QString state;
    QString reader;
    QString label;
    QString detail;
};

struct Request {
    QString input, output;
    QByteArray documentPassword;
    QString nickname;
    QString pin;
    QString reason, location;
    // Sign an existing empty signature field by its full name, or add a new
    // visible one on page (zero-based) at rect (normalized, top left origin).
    QString field;
    int page = 0;
    QRectF rect;
    // The stamp: a large name on the left and details on the right, as
    // Acrobat draws CAC signatures. Empty rect means invisible.
    QString leftText, text;
    // A picture (PNG or JPEG) drawn in the box as the signature's look.
    QString imagePath;
    // A dynamic XFA form's signature field, by its SOM name, laid out on
    // xfaPage (zero-based) at xfaRect (points from the page's top left).
    // The AcroForm field Acrobat signs such a field into is added first,
    // and that is what gets signed.
    QString xfaField;
    int xfaPage = 0;
    QRectF xfaRect;
    // The box's size in points, when the stamp's text should shrink to fit
    // it rather than run past its edges (the fields of dynamic forms are
    // often a single line tall).
    QSizeF fitTo;
};

QString databaseDir();
PdfOps::Result ensureReady();
QString findPkcs11Module(const QString &name);
QString openscModule();
CardStatus cardStatus();
QList<Certificate> certificates();

// Picks the certificate to sign forms with: on a CAC the PIV Authentication
// one (DOD ID CA), which is what DoD guidance says to sign with, rather than
// the email "Digital Signature" one (DOD EMAIL CA).
int preferredCertificate(const QList<Certificate> &certificates);

PdfOps::Result sign(const Request &request);

// Fills request.leftText and request.text the way Acrobat stamps a CAC
// signature: the signer's name large on the left, and "Digitally signed by
// NAME / Date: ..." with the reason and location on the right.
void stamp(Request &request, const Certificate &certificate);

} // namespace Signer
