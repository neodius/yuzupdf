#include "xfa.h"

#include <QDate>
#include <functional>
#include <list>
#include <QDomDocument>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <poppler-qt6.h>

// Poppler's core headers, for rewriting one object of an existing file as an
// incremental update (encrypted the same way as the rest of the file). Qt
// defines "slots" away, which some of them use as a name.
#pragma push_macro("slots")
#undef slots
#include <Annot.h>
#include <Array.h>
#include <Catalog.h>
#include <Dict.h>
#include <Form.h>
#include <Gfx.h>
#include <GlobalParams.h>
#include <Object.h>
#include <PDFDoc.h>
#include <Page.h>
#include <SplashOutputDev.h>
#include <Stream.h>
#include <XRef.h>
#include <goo/GooString.h>
#include <splash/SplashBitmap.h>
#pragma pop_macro("slots")

namespace Xfa {

namespace {

std::unique_ptr<PDFDoc> openCore(const QString &path, const QByteArray &password)
{
    if (!globalParams)
        globalParams = std::make_unique<GlobalParams>();
    std::optional<GooString> pw;
    if (!password.isEmpty())
        pw = GooString(password.toStdString());
    auto doc = std::make_unique<PDFDoc>(std::make_unique<GooString>(QFile::encodeName(path).toStdString()), pw, pw);
    if (!doc->isOk())
        return nullptr;
    return doc;
}

// The XFA packets live in the AcroForm's /XFA array: name, stream, name,
// stream. Returns the packet's indirect reference and its bytes.
bool packet(PDFDoc *doc, const char *name, Ref *ref, QByteArray *bytes)
{
    Object *acroForm = doc->getCatalog()->getAcroForm();
    if (!acroForm || !acroForm->isDict())
        return false;
    Object xfa = acroForm->dictLookup("XFA");
    if (!xfa.isArray())
        return false;
    for (int i = 0; i + 1 < xfa.arrayGetLength(); i += 2) {
        Object key = xfa.arrayGet(i, 0);
        if (!key.isString() || key.getString() != name)
            continue;
        const Object &nf = xfa.getArray()->getNF(i + 1);
        if (!nf.isRef())
            return false;
        *ref = nf.getRef();
        Object stream = xfa.arrayGet(i + 1, 0);
        if (!stream.isStream())
            return false;
        const auto data = stream.getStream()->toUnsignedChars();
        *bytes = QByteArray(reinterpret_cast<const char *>(data.data()), qsizetype(data.size()));
        return true;
    }
    return false;
}

bool hasXfa(PDFDoc *doc)
{
    Object *acroForm = doc->getCatalog()->getAcroForm();
    return acroForm && acroForm->isDict() && !acroForm->dictLookup("XFA").isNull();
}

// What the template says about a field, keyed by its path of names
// (unnamed subforms skipped), the way AcroForm names it without the
// [n] indices.
struct FieldInfo {
    QString match = "once"; // once, global, none, dataRef
    QString ref;            // for dataRef
    QStringList items;      // on, off (and neutral) values of a check box
    QString ui;             // textEdit, dateTimeEdit, numericEdit, checkButton, choiceList, ...
    bool dataPicture = false;
    bool inPageArea = false;
};

void walkTemplate(const QDomElement &element, const QStringList &path, bool inPageArea,
                  QHash<QString, FieldInfo> *fields)
{
    for (QDomElement child = element.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        const QString tag = child.tagName();
        const QString name = child.attribute("name");
        if (tag == "field" || tag == "exclGroup") {
            FieldInfo info;
            info.inPageArea = inPageArea;
            const QDomElement bind = child.firstChildElement("bind");
            if (!bind.isNull()) {
                info.match = bind.attribute("match", "once");
                info.ref = bind.attribute("ref");
                info.dataPicture = !bind.firstChildElement("picture").isNull();
            }
            // <ui> holds the widget (textEdit, dateTimeEdit, ...) next to an
            // optional edit <picture> and <extras>.
            const QDomElement ui = child.firstChildElement("ui");
            for (QDomElement w = ui.firstChildElement(); !w.isNull(); w = w.nextSiblingElement())
                if (w.tagName() != "picture" && w.tagName() != "extras")
                    info.ui = w.tagName();
            const QDomElement items = child.firstChildElement("items");
            for (QDomElement item = items.firstChildElement(); !item.isNull(); item = item.nextSiblingElement())
                info.items << item.text();
            if (!name.isEmpty())
                fields->insert((path + QStringList{name}).join('/'), info);
            if (tag == "exclGroup")
                walkTemplate(child, name.isEmpty() ? path : path + QStringList{name}, inPageArea, fields);
            continue;
        }
        if (tag == "subform" || tag == "subformSet" || tag == "area" || tag == "pageSet" || tag == "pageArea") {
            walkTemplate(child, name.isEmpty() || tag == "subformSet" ? path : path + QStringList{name},
                         inPageArea || tag == "pageArea" || tag == "pageSet", fields);
        }
    }
}

struct Segment {
    QString name;
    int index = 0;
};

// "form1[0].#subform[0].Part1[0].Name[0]" -> form1/0, Part1/0, Name/0
QList<Segment> segments(const QString &fullName)
{
    QList<Segment> out;
    static const QRegularExpression part(R"(^(.*?)(?:\[(\d+)\])?$)");
    for (const QString &raw : fullName.split('.')) {
        const auto m = part.match(raw);
        const QString name = m.captured(1);
        if (name.isEmpty() || name.startsWith('#'))
            continue;
        out << Segment{name, m.captured(2).toInt()};
    }
    return out;
}

QDomElement childAt(QDomElement parent, const QString &name, int index, bool create)
{
    int seen = 0;
    for (QDomElement e = parent.firstChildElement(name); !e.isNull(); e = e.nextSiblingElement(name)) {
        if (seen++ == index)
            return e;
    }
    if (!create)
        return {};
    QDomElement made;
    for (; seen <= index; ++seen) {
        made = parent.ownerDocument().createElement(name);
        parent.appendChild(made);
    }
    return made;
}

QDomElement findAnywhere(const QDomElement &root, const QString &name)
{
    const QDomNodeList list = root.elementsByTagName(name);
    return list.isEmpty() ? QDomElement() : list.at(0).toElement();
}

void setText(QDomElement element, const QString &value)
{
    while (element.hasChildNodes())
        element.removeChild(element.firstChild());
    if (!value.isEmpty())
        element.appendChild(element.ownerDocument().createTextNode(value));
}

// XFA stores dates canonically (2026-11-27) unless the binding says
// otherwise, whatever the field displays.
QString canonicalDate(const QString &value)
{
    const QString v = value.trimmed();
    for (const char *format : {"yyyy-MM-dd", "MM/dd/yyyy", "M/d/yyyy", "yyyyMMdd", "dd MMM yyyy", "d MMM yyyy",
                               "MMM d, yyyy", "MM-dd-yyyy", "yyyy/MM/dd"}) {
        const QDate date = QDate::fromString(v, QString::fromLatin1(format));
        if (date.isValid())
            return date.toString(Qt::ISODate);
    }
    return v;
}

QString canonicalNumber(const QString &value)
{
    QString v = value.trimmed();
    v.remove(',').remove('$');
    return v;
}

// Reader's usage-rights signature covers the original bytes and breaks with
// any edit; Acrobat then warns that the document was changed and turns its
// features off. Removing it is what Acrobat does too. A certification
// (DocMDP) stays.
bool removeUsageRights(PDFDoc *doc)
{
    XRef *xref = doc->getXRef();
    Object catalog = xref->fetch(xref->getRoot());
    if (!catalog.isDict())
        return false;
    Object perms = catalog.dictLookup("Perms");
    if (!perms.isDict() || perms.dictLookup("UR3").isNull())
        return false;
    if (perms.dictGetLength() == 1) {
        catalog.dictRemove("Perms");
    } else {
        Object kept = perms.copy();
        kept.dictRemove("UR3");
        catalog.dictSet("Perms", std::move(kept));
    }
    xref->setModifiedObject(&catalog, xref->getRoot());
    return true;
}

} // namespace

PdfOps::Result finishPdfiumSave(const QString &in, const QString &out, const QByteArray &password)
{
    auto doc = openCore(in, password);
    if (!doc)
        return PdfOps::Result::failure(QObject::tr("The form could not be opened to update it."));
    bool changed = removeUsageRights(doc.get());

    Ref ref;
    QByteArray xml;
    QByteArray updated;
    if (packet(doc.get(), "datasets", &ref, &xml)) {
        QDomDocument data;
        if (data.setContent(xml)) {
            bool trimmed = false;
            std::function<void(QDomElement)> walk = [&](QDomElement e) {
                bool leaf = true;
                for (QDomNode n = e.firstChild(); !n.isNull(); n = n.nextSibling())
                    if (n.isElement()) {
                        leaf = false;
                        walk(n.toElement());
                    }
                if (!leaf)
                    return;
                QDomNode text = e.firstChild();
                if (text.isText() && text.nodeValue().startsWith('\n')) {
                    text.setNodeValue(text.nodeValue().mid(1));
                    trimmed = true;
                }
            };
            walk(data.documentElement());
            if (trimmed) {
                updated = data.toByteArray(-1);
                XRef *xref = doc->getXRef();
                auto dict = std::make_unique<Dict>(xref);
                dict->add("Length", Object(int(updated.size())));
                // MemStream borrows `updated`, which outlives the save below.
                Object stream(std::make_unique<MemStream>(updated.constData(), 0, Goffset(updated.size()),
                                                          Object(std::move(dict))));
                xref->setModifiedObject(&stream, ref);
                changed = true;
            }
        }
    }
    if (!changed) {
        doc.reset();
        return PdfOps::atomicCopy(in, out);
    }
    if (doc->saveAs(QFile::encodeName(out).toStdString(), writeForceIncremental) != 0)
        return PdfOps::Result::failure(QObject::tr("The form could not be written."));
    return {};
}

PdfOps::Result dropUsageRights(const QString &in, const QString &out, const QByteArray &password)
{
    auto doc = openCore(in, password);
    if (!doc)
        return PdfOps::Result::failure(QObject::tr("The form could not be opened to update it."));
    if (!removeUsageRights(doc.get())) {
        doc.reset();
        return PdfOps::atomicCopy(in, out);
    }
    if (doc->saveAs(QFile::encodeName(out).toStdString(), writeForceIncremental) != 0)
        return PdfOps::Result::failure(QObject::tr("The form could not be written."));
    return {};
}

Kind kind(const QString &path, const QByteArray &password)
{
    auto doc = openCore(path, password);
    if (!doc || !hasXfa(doc.get()))
        return Kind::None;
    Object catalog = doc->getXRef()->fetch(doc->getXRef()->getRoot());
    Object needsRendering = catalog.isDict() ? catalog.dictLookup("NeedsRendering") : Object();
    if (needsRendering.isBool() && needsRendering.getBool())
        return Kind::Dynamic;
    // Static forms have real pages with fields; dynamic ones only a
    // placeholder page ("Please wait...") and no fields but the signatures
    // put into them.
    QString error;
    auto qt = PdfOps::load(path, password, &error);
    if (qt)
        for (const auto &value : PdfOps::fields(qt.get()))
            if (value.toObject().value("kind").toString() != "signature")
                return Kind::Static;
    return Kind::Dynamic;
}

QByteArray datasets(const QString &path, const QByteArray &password)
{
    auto doc = openCore(path, password);
    Ref ref;
    QByteArray bytes;
    return doc && packet(doc.get(), "datasets", &ref, &bytes) ? bytes : QByteArray();
}

PdfOps::Result syncStatic(const QString &in, const QString &out, const QByteArray &password)
{
    auto doc = openCore(in, password);
    if (!doc)
        return PdfOps::Result::failure(QObject::tr("The form could not be opened to update its XFA data."));
    if (!hasXfa(doc.get())) {
        doc.reset();
        return PdfOps::atomicCopy(in, out);
    }

    Ref datasetsRef, templateRef;
    QByteArray datasetsXml, templateXml;
    if (!packet(doc.get(), "datasets", &datasetsRef, &datasetsXml))
        return PdfOps::Result::failure(QObject::tr("This XFA form keeps its data in a way YuzuPDF can't update yet."));
    packet(doc.get(), "template", &templateRef, &templateXml);

    QDomDocument data;
    if (!data.setContent(datasetsXml, QDomDocument::ParseOption::Default))
        return PdfOps::Result::failure(QObject::tr("The form's XFA data is damaged."));
    QDomElement dataRoot;
    for (QDomElement e = data.documentElement().firstChildElement(); !e.isNull(); e = e.nextSiblingElement())
        if (e.localName() == "data" || e.tagName().endsWith(":data") || e.tagName() == "data")
            dataRoot = e;
    if (dataRoot.isNull()) {
        dataRoot = data.createElementNS("http://www.xfa.org/schema/xfa-data/1.0/", "xfa:data");
        data.documentElement().appendChild(dataRoot);
    }

    QHash<QString, FieldInfo> templateFields;
    QDomDocument templ;
    if (!templateXml.isEmpty() && templ.setContent(templateXml))
        walkTemplate(templ.documentElement(), {}, false, &templateFields);

    // The values as the AcroForm has them, from Poppler's reading of `in`.
    QString error;
    auto qt = PdfOps::load(in, password, &error);
    if (!qt)
        return PdfOps::Result::failure(error);
    const QJsonArray fields = PdfOps::fields(qt.get());
    qt.reset();

    QHash<QString, QString> radioValues; // exclGroup full name -> chosen export value
    QStringList radioOrder;
    for (const auto &value : fields) {
        const QJsonObject f = value.toObject();
        if (f["kind"].toString() != "radio")
            continue;
        const QString name = f["name"].toString();
        if (!radioValues.contains(name)) {
            radioValues.insert(name, QString());
            radioOrder << name;
        }
        if (f["checked"].toBool())
            radioValues[name] = f["caption"].toString();
    }

    auto place = [&](const QString &fullName, const FieldInfo &info) -> QDomElement {
        const QList<Segment> path = segments(fullName);
        if (path.isEmpty())
            return {};
        if (info.match == "global") {
            const QDomElement found = findAnywhere(dataRoot, path.last().name);
            if (!found.isNull())
                return found;
        }
        if (info.match == "dataRef" && !info.ref.isEmpty()) {
            QString ref = info.ref;
            ref.remove(QRegularExpression(R"(^\$(record|data)?\.?)"));
            QDomElement at = childAt(dataRoot, path.first().name, 0, true);
            for (const QString &part : ref.split('.', Qt::SkipEmptyParts)) {
                const auto parts = segments(QString(part).replace("[*]", ""));
                if (parts.isEmpty())
                    continue;
                at = childAt(at, parts.first().name, parts.first().index, true);
            }
            return at;
        }
        // Normal binding: the data mirrors the named subforms.
        QDomElement at = dataRoot;
        for (const Segment &s : path)
            at = childAt(at, s.name, s.index, true);
        return at;
    };

    auto infoFor = [&](const QString &fullName) {
        QStringList names;
        for (const Segment &s : segments(fullName))
            names << s.name;
        return templateFields.value(names.join('/'));
    };

    for (const auto &value : fields) {
        const QJsonObject f = value.toObject();
        const QString kind = f["kind"].toString(), name = f["name"].toString();
        if (kind == "signature" || kind == "push" || kind == "radio")
            continue;
        const FieldInfo info = infoFor(name);
        // Master-page fields only bind when told to; "none" never does.
        if (info.match == "none" || (info.inPageArea && info.match == "once"))
            continue;
        QString text;
        if (kind == "check") {
            const QString on = info.items.value(0, "1"), off = info.items.value(1, "0");
            text = f["checked"].toBool() ? on : off;
        } else if (kind == "choice") {
            const QJsonArray exports = f["exports"].toArray();
            QStringList chosen;
            for (const auto &index : f["current"].toArray())
                chosen << exports.at(index.toInt()).toString();
            text = chosen.isEmpty() ? f["value"].toString() : chosen.join('\n');
        } else {
            text = f["value"].toString();
            if (info.ui == "dateTimeEdit" && !info.dataPicture)
                text = canonicalDate(text);
            else if (info.ui == "numericEdit" && !info.dataPicture)
                text = canonicalNumber(text);
        }
        const QDomElement element = place(name, info);
        if (!element.isNull())
            setText(element, text);
    }
    for (const QString &name : radioOrder) {
        const FieldInfo info = infoFor(name);
        if (info.match == "none" || (info.inPageArea && info.match == "once"))
            continue;
        const QDomElement element = place(name, info);
        if (!element.isNull())
            setText(element, radioValues.value(name));
    }

    const QByteArray updated = data.toByteArray(-1);
    XRef *xref = doc->getXRef();
    bool changed = false;

    if (updated != datasetsXml) {
        auto dict = std::make_unique<Dict>(xref);
        dict->add("Length", Object(int(updated.size())));
        // MemStream borrows `updated`, which outlives the save below.
        Object stream(std::make_unique<MemStream>(updated.constData(), 0, Goffset(updated.size()), Object(std::move(dict))));
        xref->setModifiedObject(&stream, datasetsRef);
        changed = true;
    }

    if (removeUsageRights(doc.get()))
        changed = true;

    if (!changed) {
        doc.reset();
        return PdfOps::atomicCopy(in, out);
    }
    const int result = doc->saveAs(QFile::encodeName(out).toStdString(), writeForceIncremental);
    if (result != 0)
        return PdfOps::Result::failure(QObject::tr("The form's XFA data could not be written (error %1).").arg(result));
    return {};
}

namespace {

// An XFA measurement in points: 152.4mm, 12pt, 0.5in, 2cm, 1000mp; a bare
// number is inches.
double measurePoints(const QString &measure)
{
    static const QRegularExpression re(R"(^\s*(-?[0-9.]+)\s*(mm|cm|in|pt|mp)?\s*$)");
    const auto m = re.match(measure);
    if (!m.hasMatch())
        return 0;
    const double v = m.captured(1).toDouble();
    const QString unit = m.captured(2);
    if (unit == "mm")
        return v * 72 / 25.4;
    if (unit == "cm")
        return v * 72 / 2.54;
    if (unit == "pt")
        return v;
    if (unit == "mp")
        return v / 1000;
    return v * 72;
}

bool hiddenByPresence(const QDomElement &e)
{
    const QString presence = e.attribute("presence");
    return presence == "hidden" || presence == "invisible" || presence == "inactive";
}

bool isSignatureField(const QDomElement &field)
{
    return !field.firstChildElement("ui").firstChildElement("signature").isNull();
}

// The part of a field's box its caption (the space it reserves, on the
// side it's placed) and its margins take, around where the value goes.
QMarginsF contentInset(const QDomElement &field)
{
    const QDomElement margin = field.firstChildElement("margin");
    QMarginsF inset(measurePoints(margin.attribute("leftInset")), measurePoints(margin.attribute("topInset")),
                    measurePoints(margin.attribute("rightInset")), measurePoints(margin.attribute("bottomInset")));
    const QDomElement caption = field.firstChildElement("caption");
    if (!caption.isNull() && !hiddenByPresence(caption)) {
        const double reserve = measurePoints(caption.attribute("reserve"));
        const QString placement = caption.attribute("placement", "left");
        if (placement == "top")
            inset.setTop(inset.top() + reserve);
        else if (placement == "bottom")
            inset.setBottom(inset.bottom() + reserve);
        else if (placement == "right")
            inset.setRight(inset.right() + reserve);
        else
            inset.setLeft(inset.left() + reserve);
    }
    return inset;
}

// SOM names, the way Acrobat names a form's AcroForm fields: each named
// container and field by name and its index among same-named siblings,
// unnamed subforms as #subform[n]; subform sets and unnamed areas add no
// name of their own. Master pages (pageSet) are drawn on every page and
// hold no fields to sign.
void walkSignatureFields(const QDomElement &parent, const QString &prefix, QList<SignatureSlot> *out)
{
    QHash<QString, int> seen;
    for (QDomElement child = parent.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        const QString tag = child.tagName();
        if (tag != "subform" && tag != "subformSet" && tag != "area" && tag != "exclGroup" && tag != "field")
            continue;
        const QString name = child.attribute("name");
        if (tag == "subformSet" || (tag == "area" && name.isEmpty())) {
            if (!hiddenByPresence(child))
                walkSignatureFields(child, prefix, out);
            continue;
        }
        const QString segment = name.isEmpty() ? "#" + tag : name;
        const int index = seen[segment]++;
        if (hiddenByPresence(child))
            continue;
        const QString full = QString("%1%2[%3]").arg(prefix, segment).arg(index);
        if (tag == "field") {
            if (isSignatureField(child))
                *out << SignatureSlot{full, QSizeF(measurePoints(child.attribute("w")), measurePoints(child.attribute("h"))),
                                      contentInset(child)};
            continue;
        }
        walkSignatureFields(child, full + ".", out);
    }
}

// Appends `kid` to the array of refs at `key` in `owner`, creating the
// array, and saves whichever object changed.
void appendRef(XRef *xref, Object &owner, const std::function<void()> &saveOwner, const char *key, Ref kid)
{
    const Object &nf = owner.dictLookupNF(key);
    if (nf.isRef()) {
        const Ref arrayRef = nf.getRef();
        Object array = xref->fetch(arrayRef);
        if (array.isArray()) {
            array.getArray()->add(Object(kid));
            xref->setModifiedObject(&array, arrayRef);
            return;
        }
    }
    Object array = nf.isArray() ? nf.copy() : Object(std::make_unique<Array>(xref));
    array.getArray()->add(Object(kid));
    owner.dictSet(key, std::move(array));
    saveOwner();
}

// The field named `t` among the refs at `key` in `owner`.
Ref findKid(XRef *xref, const Object &owner, const char *key, const std::string &t)
{
    const Object array = owner.dictLookup(key);
    if (!array.isArray())
        return Ref::INVALID();
    for (int i = 0; i < array.arrayGetLength(); ++i) {
        const Object &nf = array.getArray()->getNF(i);
        if (!nf.isRef())
            continue;
        const Object kid = xref->fetch(nf.getRef());
        const Object name = kid.isDict() ? kid.dictLookup("T") : Object();
        if (name.isString() && name.getString() == t)
            return nf.getRef();
    }
    return Ref::INVALID();
}

} // namespace

QList<SignatureSlot> signatureFields(const QString &path, const QByteArray &password)
{
    QList<SignatureSlot> out;
    auto doc = openCore(path, password);
    Ref ref;
    QByteArray xml;
    if (!doc || !packet(doc.get(), "template", &ref, &xml))
        return out;
    QDomDocument templ;
    if (!templ.setContent(xml))
        return out;
    walkSignatureFields(templ.documentElement(), QString(), &out);
    return out;
}

PdfOps::Result addSignatureField(const QString &in, const QString &out, const QByteArray &password,
                                 const QString &name, int page, const QRectF &rect)
{
    auto doc = openCore(in, password);
    if (!doc || doc->getNumPages() < 1)
        return PdfOps::Result::failure(QObject::tr("The form could not be opened to sign it."));
    XRef *xref = doc->getXRef();
    const int pageNum = qBound(1, page + 1, doc->getNumPages());
    const Ref pageRef = *doc->getCatalog()->getPageRef(pageNum);
    const PDFRectangle &crop = doc->getPage(pageNum)->getCropBox();

    // Designer writes the AcroForm as its own object; elsewhere it may sit
    // in the catalog.
    const Ref root = xref->getRoot();
    Object catalog = xref->fetch(root);
    if (!catalog.isDict())
        return PdfOps::Result::failure(QObject::tr("The form could not be opened to sign it."));
    Ref formRef = Ref::INVALID();
    Object form;
    if (catalog.dictLookupNF("AcroForm").isRef()) {
        formRef = catalog.dictLookupNF("AcroForm").getRef();
        form = xref->fetch(formRef);
    } else {
        form = catalog.dictLookup("AcroForm");
    }
    if (!form.isDict())
        return PdfOps::Result::failure(QObject::tr("This form has no AcroForm to sign into."));
    const std::function<void()> saveForm = [&] {
        if (formRef != Ref::INVALID()) {
            xref->setModifiedObject(&form, formRef);
        } else {
            catalog.dictSet("AcroForm", form.copy());
            xref->setModifiedObject(&catalog, root);
        }
    };

    // form1[0] > page1[0] > ... : reuse the levels an earlier signature
    // made, add the rest.
    const QStringList levels = name.split('.');
    std::list<Object> held; // stable addresses for the containers below
    Object *container = &form;
    std::function<void()> saveContainer = saveForm;
    const char *key = "Fields";
    Ref parent = Ref::INVALID();
    for (int i = 0; i < levels.size(); ++i) {
        const std::string t = levels[i].toStdString();
        const bool terminal = i == levels.size() - 1;
        Ref found = findKid(xref, *container, key, t);
        if (terminal && found != Ref::INVALID())
            return PdfOps::atomicCopy(in, out); // there already, to sign as it is
        if (found == Ref::INVALID()) {
            Object node(std::make_unique<Dict>(xref));
            node.dictSet("T", Object(std::string(t)));
            if (parent != Ref::INVALID())
                node.dictSet("Parent", Object(parent));
            if (terminal) {
                node.dictSet("Type", Object::name("Annot"));
                node.dictSet("Subtype", Object::name("Widget"));
                node.dictSet("FT", Object::name("Sig"));
                node.dictSet("F", Object(4)); // print
                auto box = std::make_unique<Array>(xref);
                box->add(Object(crop.x1 + rect.left()));
                box->add(Object(crop.y2 - rect.bottom()));
                box->add(Object(crop.x1 + rect.right()));
                box->add(Object(crop.y2 - rect.top()));
                node.dictSet("Rect", Object(std::move(box)));
                node.dictSet("P", Object(pageRef));
            }
            found = xref->addIndirectObject(node);
            appendRef(xref, *container, saveContainer, key, found);
        }
        if (terminal) {
            held.push_back(xref->fetch(pageRef));
            Object &pageObject = held.back();
            appendRef(xref, pageObject, [&] { xref->setModifiedObject(&pageObject, pageRef); }, "Annots", found);
            break;
        }
        held.push_back(xref->fetch(found));
        Object *next = &held.back();
        if (!next->isDict())
            return PdfOps::Result::failure(QObject::tr("The form's field %1 is damaged.").arg(levels[i]));
        container = next;
        saveContainer = [xref, next, found] { xref->setModifiedObject(next, found); };
        key = "Kids";
        parent = found;
    }
    // Acrobat refuses to show a signature over its usage-rights stamp.
    removeUsageRights(doc.get());
    if (doc->saveAs(QFile::encodeName(out).toStdString(), writeForceIncremental) != 0)
        return PdfOps::Result::failure(QObject::tr("The signature field could not be added."));
    return {};
}

QImage fieldAppearance(const QString &path, const QByteArray &password, const QString &name, const QSize &size)
{
    if (size.isEmpty())
        return {};
    auto doc = openCore(path, password);
    Form *form = doc ? doc->getCatalog()->getForm() : nullptr;
    FormField *field = form ? form->findFieldByFullyQualifiedName(name.toStdString()) : nullptr;
    if (!field || field->getNumWidgets() < 1)
        return {};
    const std::shared_ptr<AnnotWidget> annot = field->getWidget(0)->getWidgetAnnotation();
    if (!annot || annot->getPageNum() < 1 || annot->getPageNum() > doc->getNumPages())
        return {};
    double x1, y1, x2, y2;
    annot->getRect(&x1, &y1, &x2, &y2);
    if (x2 - x1 <= 0 || y2 - y1 <= 0)
        return {};
    Page *page = doc->getPage(annot->getPageNum());
    const PDFRectangle &crop = page->getCropBox();
    const double hDPI = 72.0 * size.width() / (x2 - x1), vDPI = 72.0 * size.height() / (y2 - y1);

    // Only the widget: a Gfx for the slice of the page under it, with the
    // widget drawn and the page's own content left out.
    // No paper color: what the widget doesn't cover stays transparent.
    SplashOutputDev out(splashModeXBGR8, 4, nullptr, true);
    out.setFontAntialias(true);
    out.setVectorAntialias(true);
    out.startDoc(doc.get());
    {
        auto gfx = page->createGfx(&out, hDPI, vDPI, 0, false, true, int((x1 - crop.x1) * hDPI / 72 + 0.5),
                                   int((crop.y2 - y2) * vDPI / 72 + 0.5), size.width(), size.height(), nullptr, nullptr);
        if (!gfx)
            return {};
        annot->draw(gfx.get(), false);
    }
    SplashBitmap *bitmap = out.getBitmap();
    if (!bitmap || !bitmap->convertToXBGR(SplashBitmap::conversionAlphaPremultiplied))
        return {};
    const int w = qMin(bitmap->getWidth(), size.width()), h = qMin(bitmap->getHeight(), size.height());
    const QImage view(bitmap->getDataPtr(), bitmap->getWidth(), bitmap->getHeight(), bitmap->getRowSize(),
                      QImage::Format_ARGB32_Premultiplied);
    return view.copy(0, 0, w, h).convertToFormat(QImage::Format_ARGB32);
}

} // namespace Xfa
