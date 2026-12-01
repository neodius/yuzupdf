#include "annotedit.h"

#include <QFile>
#include <QObject>
#include <QUuid>
#include <cmath>

#pragma push_macro("slots")
#undef slots
#include <Annot.h>
#include <Array.h>
#include <Dict.h>
#include <GlobalParams.h>
#include <Object.h>
#include <PDFDoc.h>
#include <Page.h>
#include <SplashOutputDev.h>
#include <Stream.h>
#include <UTF.h>
#include <XRef.h>
#include <goo/GooString.h>
#pragma pop_macro("slots")

namespace AnnotEdit {

namespace {

std::unique_ptr<PDFDoc> openCore(const QString &path, const QByteArray &password)
{
    if (!globalParams)
        globalParams = std::make_unique<GlobalParams>();
    std::optional<GooString> pw;
    if (!password.isEmpty())
        pw = GooString(password.toStdString());
    auto doc = std::make_unique<PDFDoc>(std::make_unique<GooString>(QFile::encodeName(path).toStdString()), pw, pw);
    return doc->isOk() ? std::move(doc) : nullptr;
}

QString nameOf(const Annot *annot)
{
    const GooString *name = annot->getUniqueName();
    // The conversion can leave a terminating NUL in the string.
    return name ? QString::fromUtf8(TextStringToUtf8(name->toStr()).c_str()) : QString();
}

// The page as shown is the crop box turned by /Rotate; poppler-qt6 (and
// the window) measure annotations there, normalized, from the top left.
struct Frame {
    PDFRectangle crop;
    int rotate = 0;

    QPointF toPdf(double u, double v) const
    {
        const double w = crop.x2 - crop.x1, h = crop.y2 - crop.y1;
        switch (rotate) {
        case 90: return {crop.x1 + v * w, crop.y1 + u * h};
        case 180: return {crop.x2 - u * w, crop.y1 + v * h};
        case 270: return {crop.x2 - v * w, crop.y2 - u * h};
        default: return {crop.x1 + u * w, crop.y2 - v * h};
        }
    }
    QPointF toShown(double x, double y) const
    {
        const double w = crop.x2 - crop.x1, h = crop.y2 - crop.y1;
        switch (rotate) {
        case 90: return {(y - crop.y1) / h, (x - crop.x1) / w};
        case 180: return {(crop.x2 - x) / w, (y - crop.y1) / h};
        case 270: return {(crop.y2 - y) / h, (crop.x2 - x) / w};
        default: return {(x - crop.x1) / w, (crop.y2 - y) / h};
        }
    }
    QRectF toPdf(const QRectF &r) const { return QRectF(toPdf(r.left(), r.top()), toPdf(r.right(), r.bottom())).normalized(); }
    QRectF toShown(const QRectF &r) const
    {
        return QRectF(toShown(r.left(), r.top()), toShown(r.right(), r.bottom())).normalized();
    }
};

Frame frameOf(Page *page)
{
    return {page->getCropBox(), ((page->getRotate() % 360) + 360) % 360};
}

Annot *findAnnot(Page *page, const QString &name)
{
    if (name.isEmpty())
        return nullptr;
    Annots *annots = page->getAnnots();
    if (!annots)
        return nullptr;
    for (const auto &annot : annots->getAnnots())
        if (nameOf(annot.get()) == name)
            return annot.get();
    return nullptr;
}

// Poppler 26.10 subsets the fonts of every changed text box when it saves,
// and writes the result into its appearance through a pointer into a copy
// it has already dropped (AnnotFreeText::subsetFonts) -- a crash when that
// appearance is still the one read from the file, which nothing else holds.
// Handing the box its own appearance back keeps it held while it saves.
void holdTextBoxAppearance(Annot *annot)
{
    if (annot->getType() != Annot::typeFreeText)
        return;
    Object appearance = annot->getAppearance();
    if (appearance.isStream())
        annot->setNewAppearance(std::move(appearance));
}

double number(const Object &o, double fallback = 0)
{
    return o.isNum() ? o.getNum() : fallback;
}

} // namespace

QHash<QString, Extra> extras(const QString &path, const QByteArray &password, int pageIndex)
{
    QHash<QString, Extra> out;
    auto doc = openCore(path, password);
    if (!doc || pageIndex < 0 || pageIndex >= doc->getNumPages())
        return out;
    Page *page = doc->getPage(pageIndex + 1);
    Annots *annots = page ? page->getAnnots() : nullptr;
    if (!annots)
        return out;
    const Frame frame = frameOf(page);
    for (const auto &annot : annots->getAnnots()) {
        const Object &dict = annot->getAnnotObj();
        if (!dict.isDict())
            continue;
        const Object box = dict.dictLookup("YuzuPDFBox");
        if (!box.isArray() || box.arrayGetLength() != 4)
            continue;
        const QRectF pdf(QPointF(number(box.arrayGet(0, 0)), number(box.arrayGet(1, 0))),
                         QPointF(number(box.arrayGet(2, 0)), number(box.arrayGet(3, 0))));
        out.insert(nameOf(annot.get()), Extra{number(dict.dictLookup("YuzuPDFRotate")), frame.toShown(pdf.normalized())});
    }
    return out;
}

PdfOps::Result nameUnnamed(const QString &in, const QString &out, const QByteArray &password, int pageIndex, bool *changed)
{
    *changed = false;
    auto doc = openCore(in, password);
    if (!doc || pageIndex < 0 || pageIndex >= doc->getNumPages())
        return PdfOps::Result::failure(QObject::tr("The document couldn't be opened to move that."));
    Page *page = doc->getPage(pageIndex + 1);
    Annots *annots = page ? page->getAnnots() : nullptr;
    if (!annots)
        return {};
    // Popups ride along with their parent; form fields and links aren't
    // moved here, but their names still count as taken.
    const auto movable = [](const Annot *a) {
        const auto type = a->getType();
        return type != Annot::typePopup && type != Annot::typeWidget && type != Annot::typeLink;
    };
    QHash<QString, int> uses;
    for (const auto &annot : annots->getAnnots())
        if (annot->getType() != Annot::typePopup)
            ++uses[nameOf(annot.get())];
    for (const auto &annot : annots->getAnnots()) {
        const QString name = nameOf(annot.get());
        if (!movable(annot.get()) || (!name.isEmpty() && uses.value(name) == 1))
            continue;
        const QString unique = "yuzupdf-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        GooString goo(unique.toStdString());
        annot->setName(&goo);
        holdTextBoxAppearance(annot.get());
        --uses[name];
        uses[unique] = 1;
        *changed = true;
    }
    if (!*changed)
        return {};
    if (doc->saveAs(QFile::encodeName(out).toStdString(), writeForceIncremental) != 0)
        return PdfOps::Result::failure(QObject::tr("The document couldn't be written."));
    return {};
}

PdfOps::Result place(const QString &in, const QString &out, const QByteArray &password, int pageIndex,
                     const QString &name, const QRectF &shownBox, double rotation)
{
    auto doc = openCore(in, password);
    if (!doc || pageIndex < 0 || pageIndex >= doc->getNumPages())
        return PdfOps::Result::failure(QObject::tr("The document couldn't be opened to move that."));
    Page *page = doc->getPage(pageIndex + 1);
    Annot *annot = page ? findAnnot(page, name) : nullptr;
    if (!annot)
        return PdfOps::Result::failure(QObject::tr("That comment is gone."));
    const Frame frame = frameOf(page);
    const QRectF box = frame.toPdf(shownBox);
    if (box.width() < 1 || box.height() < 1)
        return PdfOps::Result::failure(QObject::tr("That's too small."));

    // A picture's appearance is all there is of it: keep it, stretched to
    // the new box. Everything else is drawn again at the new size.
    const bool picture = annot->getType() == Annot::typeStamp;
    Object appearance = picture ? annot->getAppearance() : Object();
    annot->setRect(box.left(), box.top(), box.right(), box.bottom());
    if (!picture) {
        // Drawing the page makes Poppler generate the missing appearance.
        SplashOutputDev splash(splashModeRGB8, 4, nullptr, true);
        splash.startDoc(doc.get());
        doc->displayPage(&splash, pageIndex + 1, 12, 12, 0, false, true, false);
        appearance = annot->getAppearance();
    }
    if (!appearance.isStream())
        return PdfOps::Result::failure(QObject::tr("That can't be drawn to move it."));

    // Turned by its /Matrix (counterclockwise in PDF space is clockwise as
    // shown, read the other way), inside the box that holds it turned.
    const double radians = -rotation * M_PI / 180, c = std::cos(radians), s = std::sin(radians);
    Dict *dict = appearance.getStream()->getDict();
    if (std::abs(rotation) < 0.01) {
        dict->remove("Matrix");
    } else {
        auto matrix = std::make_unique<Array>(doc->getXRef());
        for (double v : {c, s, -s, c, 0.0, 0.0})
            matrix->add(Object(v));
        dict->set("Matrix", Object(std::move(matrix)));
    }
    const double w = box.width(), h = box.height();
    const double W = std::abs(w * c) + std::abs(h * s), H = std::abs(w * s) + std::abs(h * c);
    const QPointF centre = box.center();
    // The rect first: changing it drops the appearance.
    annot->setRect(centre.x() - W / 2, centre.y() - H / 2, centre.x() + W / 2, centre.y() + H / 2);
    annot->setNewAppearance(std::move(appearance));

    // Where it was placed, unturned, for the next move.
    XRef *xref = doc->getXRef();
    Object obj = xref->fetch(annot->getRef());
    if (obj.isDict()) {
        auto kept = std::make_unique<Array>(xref);
        for (double v : {box.left(), box.top(), box.right(), box.bottom()})
            kept->add(Object(v));
        obj.dictSet("YuzuPDFBox", Object(std::move(kept)));
        if (std::abs(rotation) < 0.01)
            obj.dictRemove("YuzuPDFRotate");
        else
            obj.dictSet("YuzuPDFRotate", Object(rotation));
        xref->setModifiedObject(&obj, annot->getRef());
    }
    if (doc->saveAs(QFile::encodeName(out).toStdString(), writeForceIncremental) != 0)
        return PdfOps::Result::failure(QObject::tr("The document couldn't be written."));
    return {};
}

} // namespace AnnotEdit
