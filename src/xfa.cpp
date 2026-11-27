#include "xfa.h"

#include <QDate>
#include <functional>
#include <QDomDocument>
#include <QFile>
#include <QHash>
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
#include <Array.h>
#include <Catalog.h>
#include <Dict.h>
#include <GlobalParams.h>
#include <Object.h>
#include <PDFDoc.h>
#include <Stream.h>
#include <XRef.h>
#include <goo/GooString.h>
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
    // placeholder page ("Please wait...") and no fields.
    QString error;
    auto qt = PdfOps::load(path, password, &error);
    return qt && !PdfOps::fields(qt.get()).isEmpty() ? Kind::Static : Kind::Dynamic;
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

} // namespace Xfa
