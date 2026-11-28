#include "signfield.h"

#include <QFile>
#include <QImage>
#include <QObject>

#pragma push_macro("slots")
#undef slots
#include <Annot.h>
#include <AnnotStampImageHelper.h>
#include <Catalog.h>
#include <Form.h>
#include <GlobalParams.h>
#include <PDFDoc.h>
#include <goo/GooString.h>
#pragma pop_macro("slots")

// "UTF-16 big endian strings with BOM", as the core signing API wants them.
static GooString pdfText(const QString &text)
{
    std::string bytes = "\xFE\xFF";
    for (QChar c : text) {
        bytes.push_back(char(c.unicode() >> 8));
        bytes.push_back(char(c.unicode() & 0xff));
    }
    return GooString(bytes);
}

// Signs the empty signature field `request.field` with the picture at
// request.imagePath as its whole appearance.
PdfOps::Result signFieldWithImage(const Signer::Request &request)
{
    if (!globalParams)
        globalParams = std::make_unique<GlobalParams>();
    std::optional<GooString> pw;
    if (!request.documentPassword.isEmpty())
        pw = GooString(request.documentPassword.toStdString());
    PDFDoc doc(std::make_unique<GooString>(QFile::encodeName(request.input).toStdString()), pw, pw);
    if (!doc.isOk())
        return PdfOps::Result::failure(QObject::tr("The document couldn't be opened for signing."));
    Form *form = doc.getCatalog()->getForm();
    FormField *field = form ? form->findFieldByFullyQualifiedName(request.field.toStdString()) : nullptr;
    if (!field || field->getType() != formSignature || field->getNumWidgets() < 1)
        return PdfOps::Result::failure(QObject::tr("There is no signature field named %1.").arg(request.field));
    auto *signatureField = static_cast<FormFieldSignature *>(field);
    auto *widget = static_cast<FormWidgetSignature *>(field->getWidget(0));

    QImage image(request.imagePath);
    if (image.isNull())
        return PdfOps::Result::failure(QObject::tr("The signature's picture couldn't be read."));
    image = image.convertToFormat(QImage::Format_ARGB32);
    const int w = image.width(), h = image.height();
    std::vector<char> rgb, alpha;
    rgb.reserve(size_t(w) * h * 3);
    alpha.reserve(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            rgb.push_back(char(qRed(line[x])));
            rgb.push_back(char(qGreen(line[x])));
            rgb.push_back(char(qBlue(line[x])));
            alpha.push_back(char(qAlpha(line[x])));
        }
    }
    AnnotStampImageHelper mask(&doc, w, h, ColorSpace::DeviceGray, 8, std::move(alpha));
    AnnotStampImageHelper picture(&doc, w, h, ColorSpace::DeviceRGB, 8, std::move(rgb), mask.getRef());
    signatureField->setImageResource(picture.getRef());
    // Poppler draws the picture only for a signature with some text, and
    // builds the look before it sets that text; a single space, set early,
    // gets the picture drawn and adds nothing visible.
    const GooString blank(" ");
    signatureField->setCustomAppearanceContent(blank);

    CryptoSign::SigningOperationData data;
    data.nickName = request.nickname.toStdString();
    data.type = CryptoSign::SMimeSignatureType::adbe_pkcs7_detached;
    const GooString reason = pdfText(request.reason), location = pdfText(request.location);
    const auto error = widget->signDocumentWithAppearance(QFile::encodeName(request.output).toStdString(), data,
                                                          request.reason.isEmpty() ? nullptr : &reason,
                                                          request.location.isEmpty() ? nullptr : &location, pw, pw,
                                                          blank, GooString(), 1, 1, std::make_unique<AnnotColor>(0.0), 0,
                                                          nullptr, nullptr);
    if (error)
        return PdfOps::Result::failure(QObject::tr("Signing failed (%1).").arg(int(error->type)), "sign");
    return {};
}

