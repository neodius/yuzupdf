#include "signfield.h"

#include <QFile>
#include <QImage>
#include <QObject>
#include <QStringList>
#include <functional>

#pragma push_macro("slots")
#undef slots
#include <Annot.h>
#include <AnnotStampImageHelper.h>
#include <Catalog.h>
#include <Form.h>
#include <Array.h>
#include <Dict.h>
#include <Object.h>
#include <Page.h>
#include <UTF.h>
#include <XRef.h>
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


namespace {

QString fieldName(const FormField *field)
{
    const GooString *name = field->getFullyQualifiedName();
    // The conversion can leave a terminating NUL in the string.
    return name ? QString::fromUtf8(TextStringToUtf8(name->toStr()).c_str()) : QString();
}

void collectSignatureFields(FormField *field, QList<FormField *> *out)
{
    if (!field)
        return;
    if (field->getNumChildren() > 0) {
        for (int i = 0; i < field->getNumChildren(); ++i)
            collectSignatureFields(field->getChildren(i), out);
        return;
    }
    if (field->getType() == formSignature)
        *out << field;
}

// Removes `ref` from the array at dict[key] (a direct or indirect array),
// saving whichever object holds it.
bool removeFromArray(XRef *xref, Object &owner, Ref ownerRef, const char *key, Ref ref)
{
    if (!owner.isDict())
        return false;
    const Object &nf = owner.dictLookupNF(key);
    const bool indirect = nf.isRef();
    const Ref arrayRef = indirect ? nf.getRef() : Ref::INVALID();
    Object array = indirect ? xref->fetch(arrayRef) : nf.copy();
    if (!array.isArray())
        return false;
    bool removed = false;
    for (int i = array.arrayGetLength() - 1; i >= 0; --i) {
        const Object &item = array.getArray()->getNF(i);
        if (item.isRef() && item.getRef() == ref) {
            array.getArray()->remove(i);
            removed = true;
        }
    }
    if (!removed)
        return false;
    if (indirect) {
        xref->setModifiedObject(&array, arrayRef);
    } else {
        owner.dictSet(key, std::move(array));
        if (ownerRef != Ref::INVALID())
            xref->setModifiedObject(&owner, ownerRef);
    }
    return true;
}

} // namespace

PdfOps::Result clearSignatures(const QString &in, const QString &out, const QByteArray &password,
                               const QStringList &names, bool removeFields, int *cleared)
{
    if (cleared)
        *cleared = 0;
    if (!globalParams)
        globalParams = std::make_unique<GlobalParams>();
    std::optional<GooString> pw;
    if (!password.isEmpty())
        pw = GooString(password.toStdString());
    PDFDoc doc(std::make_unique<GooString>(QFile::encodeName(in).toStdString()), pw, pw);
    if (!doc.isOk())
        return PdfOps::Result::failure(QObject::tr("The document couldn't be opened to clear its signatures."));
    Form *form = doc.getCatalog()->getForm();
    if (!form)
        return PdfOps::Result::failure(QObject::tr("This document has no signatures to clear."));
    XRef *xref = doc.getXRef();

    QList<FormField *> all;
    for (int i = 0; i < form->getNumFields(); ++i)
        collectSignatureFields(form->getRootField(i), &all);
    // Fields added to a page after the form was written can be reached
    // only through the page's widgets.
    for (int p = 1; p <= doc.getNumPages(); ++p) {
        Page *page = doc.getPage(p);
        if (!page)
            continue;
        const auto widgets = page->getFormWidgets();
        for (int w = 0; widgets && w < widgets->getNumWidgets(); ++w) {
            FormField *field = widgets->getWidget(w)->getField();
            if (field && field->getType() == formSignature && !all.contains(field))
                all << field;
        }
    }

    // The certification signature's /DocMDP, if it's one being cleared.
    const Ref root = xref->getRoot();
    Object catalog = xref->fetch(root);
    Ref certification = Ref::INVALID();
    if (catalog.isDict()) {
        const Object perms = catalog.dictLookup("Perms");
        if (perms.isDict() && perms.dictLookupNF("DocMDP").isRef())
            certification = perms.dictLookupNF("DocMDP").getRef();
    }

    int count = 0;
    QStringList missing = names;
    for (FormField *field : std::as_const(all)) {
        const QString name = fieldName(field);
        if (!names.isEmpty() && !names.contains(name))
            continue;
        missing.removeAll(name);
        const Ref fieldRef = field->getRef();
        Object dict = xref->fetch(fieldRef);
        if (!dict.isDict())
            continue;
        const Object &value = dict.dictLookupNF("V");
        const bool isSigned = !value.isNull();
        if (!isSigned && !removeFields)
            continue;
        if (isSigned) {
            if (value.isRef() && value.getRef() == certification && catalog.isDict()) {
                Object perms = catalog.dictLookup("Perms").copy();
                perms.dictRemove("DocMDP");
                if (perms.dictGetLength() == 0)
                    catalog.dictRemove("Perms");
                else
                    catalog.dictSet("Perms", std::move(perms));
                xref->setModifiedObject(&catalog, root);
            }
            ++count;
        }

        if (removeFields) {
            // Off every page, then out of its parent (or the form).
            for (int w = 0; w < field->getNumWidgets(); ++w) {
                FormWidget *widget = field->getWidget(w);
                const Ref widgetRef = widget->getRef();
                for (int p = 1; p <= doc.getNumPages(); ++p) {
                    const Ref *pageRef = doc.getCatalog()->getPageRef(p);
                    if (!pageRef)
                        continue;
                    Object page = xref->fetch(*pageRef);
                    removeFromArray(xref, page, *pageRef, "Annots", widgetRef);
                }
                if (widgetRef != fieldRef) {
                    removeFromArray(xref, dict, fieldRef, "Kids", widgetRef);
                }
            }
            const Object &parentNF = dict.dictLookupNF("Parent");
            if (parentNF.isRef()) {
                Object parent = xref->fetch(parentNF.getRef());
                removeFromArray(xref, parent, parentNF.getRef(), "Kids", fieldRef);
            } else {
                Object *acroForm = doc.getCatalog()->getAcroForm();
                const Object formNF = catalog.isDict() ? catalog.dictLookupNF("AcroForm").copy() : Object();
                if (formNF.isRef()) {
                    Object formDict = xref->fetch(formNF.getRef());
                    removeFromArray(xref, formDict, formNF.getRef(), "Fields", fieldRef);
                } else if (acroForm && acroForm->isDict()) {
                    Object formDict = acroForm->copy();
                    if (removeFromArray(xref, formDict, Ref::INVALID(), "Fields", fieldRef)) {
                        catalog.dictSet("AcroForm", std::move(formDict));
                        xref->setModifiedObject(&catalog, root);
                    }
                }
            }
            continue;
        }

        // Kept as an empty field: no value, no signed look, unlocked.
        dict.dictRemove("V");
        for (int w = 0; w < field->getNumWidgets(); ++w) {
            const Ref widgetRef = field->getWidget(w)->getRef();
            if (widgetRef == fieldRef) {
                dict.dictRemove("AP");
                dict.dictRemove("AS");
                continue;
            }
            Object widget = xref->fetch(widgetRef);
            if (widget.isDict()) {
                widget.dictRemove("AP");
                widget.dictRemove("AS");
                xref->setModifiedObject(&widget, widgetRef);
            }
        }
        // A field that was read-only only because it was signed opens up.
        const Object flags = dict.dictLookup("Ff");
        if (flags.isInt() && (flags.getInt() & 1))
            dict.dictSet("Ff", Object(flags.getInt() & ~1));
        xref->setModifiedObject(&dict, fieldRef);
    }
    if (!names.isEmpty() && !missing.isEmpty())
        return PdfOps::Result::failure(QObject::tr("There is no signature field named %1.").arg(missing.first()));
    if (count == 0 && !removeFields)
        return PdfOps::Result::failure(QObject::tr("There are no signatures to clear."), "nothing");
    if (doc.saveAs(QFile::encodeName(out).toStdString(), writeForceIncremental) != 0)
        return PdfOps::Result::failure(QObject::tr("The document couldn't be written."));
    if (cleared)
        *cleared = count;
    return {};
}
