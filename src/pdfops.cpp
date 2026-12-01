#include "pdfops.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <algorithm>
#include <poppler-annotation.h>
#include <poppler-form.h>
#include <poppler-qt6.h>
#include <pwd.h>
#include <unistd.h>

namespace PdfOps {

namespace {

// Poppler reports rects on rotated pages in display space but sometimes
// with a negative width or height; QML wants them upright.
QJsonObject rectJson(const QRectF &rect)
{
    const QRectF r = rect.normalized();
    return {{"x", r.x()}, {"y", r.y()}, {"w", r.width()}, {"h", r.height()}};
}

// Annotations carry an author; use the account's full name the way other
// PDF tools do, and the login name when there is none.
QString authorName()
{
    if (const passwd *pw = getpwuid(getuid())) {
        const QString gecos = QString::fromLocal8Bit(pw->pw_gecos).section(',', 0, 0).trimmed();
        if (!gecos.isEmpty())
            return gecos;
        return QString::fromLocal8Bit(pw->pw_name);
    }
    return qEnvironmentVariable("USER");
}

// Every annotation YuzuPDF makes gets a unique name, so it can be found
// again to move it.
void nameNew(Poppler::Annotation &annotation)
{
    annotation.setUniqueName("yuzupdf-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
}

Poppler::Annotation::Style styleWith(const Poppler::Annotation &annotation, const QString &color, double width = 1)
{
    Poppler::Annotation::Style style = annotation.style();
    style.setColor(QColor(color));
    style.setOpacity(1.0);
    style.setWidth(width);
    return style;
}

std::unique_ptr<Poppler::Page> pageAt(Poppler::Document *doc, int page, Result *error)
{
    if (!doc || page < 0 || page >= doc->numPages()) {
        *error = Result::failure(QObject::tr("There is no page %1.").arg(page + 1));
        return nullptr;
    }
    auto p = doc->page(page);
    if (!p)
        *error = Result::failure(QObject::tr("Page %1 could not be read.").arg(page + 1));
    return p;
}

QString pageList(const QList<int> &zeroBased)
{
    QStringList parts;
    for (int p : zeroBased)
        parts << QString::number(p + 1);
    return parts.join(',');
}

int countPages(const QString &path, const QByteArray &password)
{
    QString error;
    auto doc = load(path, password, &error);
    return doc ? doc->numPages() : -1;
}

QString kindOf(Poppler::FormField *field)
{
    switch (field->type()) {
    case Poppler::FormField::FormText:
        return "text";
    case Poppler::FormField::FormChoice:
        return "choice";
    case Poppler::FormField::FormSignature:
        return "signature";
    case Poppler::FormField::FormButton:
        switch (static_cast<Poppler::FormFieldButton *>(field)->buttonType()) {
        case Poppler::FormFieldButton::CheckBox:
            return "check";
        case Poppler::FormFieldButton::Radio:
            return "radio";
        default:
            return "push";
        }
    }
    return "unknown";
}

bool truthy(const QString &value)
{
    const QString v = value.trimmed().toLower();
    return v == "1" || v == "true" || v == "yes" || v == "on" || v == "x" || v == "checked";
}

QString annotationType(Poppler::Annotation::SubType type)
{
    switch (type) {
    case Poppler::Annotation::AText: return "text";
    case Poppler::Annotation::ALine: return "line";
    case Poppler::Annotation::AGeom: return "shape";
    case Poppler::Annotation::AHighlight: return "highlight";
    case Poppler::Annotation::AStamp: return "stamp";
    case Poppler::Annotation::AInk: return "ink";
    case Poppler::Annotation::ACaret: return "caret";
    case Poppler::Annotation::AFileAttachment: return "attachment";
    case Poppler::Annotation::ASound: return "sound";
    default: return {};
    }
}

} // namespace

Result runQpdf(QStringList args, const QByteArray &password, QByteArray *output)
{
    const QString qpdf = qpdfPath();
    if (qpdf.isEmpty())
        return Result::failure(QObject::tr("qpdf is not installed, so pages can't be changed. Install the qpdf package from your distribution."));
    // The password goes in on stdin, never on the command line where other
    // users could read it from the process list.
    if (!password.isEmpty())
        args.prepend("--password-file=-");
    args.prepend("--warning-exit-0");
    QProcess process;
    process.start(qpdf, args);
    if (!process.waitForStarted(5000))
        return Result::failure(QObject::tr("qpdf could not be started."));
    if (!password.isEmpty())
        process.write(password + "\n");
    process.closeWriteChannel();
    QByteArray printed;
    // Read as it comes, so a large JSON can't fill the pipe and stall qpdf.
    while (process.state() != QProcess::NotRunning) {
        process.waitForReadyRead(120000);
        printed += process.readAllStandardOutput();
    }
    printed += process.readAllStandardOutput();
    if (output)
        *output = printed;
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const QString detail = QString::fromUtf8(process.readAllStandardError()).trimmed();
        return Result::failure(QObject::tr("qpdf failed: %1").arg(detail.isEmpty() ? QObject::tr("unknown error") : detail));
    }
    return {};
}

QString qpdfPath()
{
    return QStandardPaths::findExecutable("qpdf");
}

int pageCount(const QString &path, const QByteArray &password)
{
    return countPages(path, password);
}

std::unique_ptr<Poppler::Document> load(const QString &path, const QByteArray &password, QString *error,
                                        bool *needsPassword)
{
    if (needsPassword)
        *needsPassword = false;
    if (!QFileInfo(path).isFile()) {
        if (error)
            *error = QObject::tr("%1 doesn't exist.").arg(path);
        return nullptr;
    }
    auto doc = Poppler::Document::load(path, password, password);
    if (!doc) {
        if (error)
            *error = QObject::tr("%1 isn't a PDF, or is too damaged to open.").arg(QFileInfo(path).fileName());
        return nullptr;
    }
    if (doc->isLocked()) {
        if (needsPassword)
            *needsPassword = true;
        if (error)
            *error = password.isEmpty() ? QObject::tr("This PDF is protected by a password.")
                                        : QObject::tr("That password doesn't open this PDF.");
        return nullptr;
    }
    doc->setRenderHint(Poppler::Document::Antialiasing);
    doc->setRenderHint(Poppler::Document::TextAntialiasing);
    doc->setRenderHint(Poppler::Document::TextHinting);
    doc->setRenderHint(Poppler::Document::ThinLineSolid);
    return doc;
}

Result saveWithChanges(Poppler::Document *doc, const QString &out)
{
    auto converter = doc->pdfConverter();
    converter->setOutputFileName(out);
    converter->setPDFOptions(Poppler::PDFConverter::WithChanges);
    if (!converter->convert())
        return Result::failure(QObject::tr("The PDF could not be written to %1.").arg(out));
    return {};
}

Result atomicCopy(const QString &from, const QString &to)
{
    QFile source(from);
    if (!source.open(QIODevice::ReadOnly))
        return Result::failure(QObject::tr("%1 could not be read.").arg(from));
    QSaveFile target(to);
    if (!target.open(QIODevice::WriteOnly))
        return Result::failure(QObject::tr("%1 can't be written: %2").arg(to, target.errorString()));
    while (!source.atEnd()) {
        const QByteArray chunk = source.read(1 << 20);
        if (target.write(chunk) != chunk.size()) {
            target.cancelWriting();
            return Result::failure(QObject::tr("Writing %1 failed: %2").arg(to, target.errorString()));
        }
    }
    if (!target.commit())
        return Result::failure(QObject::tr("Saving %1 failed: %2").arg(to, target.errorString()));
    return {};
}

Result deletePages(const QString &in, const QString &out, const QList<int> &pages, const QByteArray &password)
{
    const int count = countPages(in, password);
    QList<int> keep;
    for (int i = 0; i < count; ++i)
        if (!pages.contains(i))
            keep << i;
    if (keep.isEmpty())
        return Result::failure(QObject::tr("A PDF needs at least one page."));
    return runQpdf({in, "--pages", ".", pageList(keep), "--", out}, password);
}

Result rotatePage(const QString &in, const QString &out, int page, int degrees, const QByteArray &password)
{
    const int normalized = ((degrees % 360) + 360) % 360;
    const QString angle = normalized == 270 ? "-90" : "+" + QString::number(normalized);
    return runQpdf({in, out, QString("--rotate=%1:%2").arg(angle).arg(page + 1)}, password);
}

Result movePage(const QString &in, const QString &out, int from, int to, const QByteArray &password)
{
    const int count = countPages(in, password);
    if (from < 0 || from >= count || to < 0 || to >= count)
        return Result::failure(QObject::tr("That page can't move there."));
    QList<int> order;
    for (int i = 0; i < count; ++i)
        order << i;
    order.move(from, to);
    return runQpdf({in, "--pages", ".", pageList(order), "--", out}, password);
}

Result insertPdf(const QString &in, const QString &out, const QString &other, int afterPage,
                 const QByteArray &password)
{
    const int count = countPages(in, password);
    if (count < 0)
        return Result::failure(QObject::tr("The document could not be read."));
    QString error;
    bool locked = false;
    if (!load(other, {}, &error, &locked))
        return Result::failure(locked ? QObject::tr("%1 is password protected; remove its password first.")
                                            .arg(QFileInfo(other).fileName())
                                      : error);
    const int after = std::clamp(afterPage + 1, 0, count); // pages of ours before the insert
    QStringList args{in, "--pages"};
    if (after > 0)
        args << "." << QString("1-%1").arg(after);
    args << other << "1-z";
    if (after < count)
        args << "." << QString("%1-%2").arg(after + 1).arg(count);
    args << "--" << out;
    return runQpdf(args, password);
}

Poppler::FormField *findField(Poppler::Document *doc, int page, int id,
                              std::vector<std::unique_ptr<Poppler::FormField>> &holder)
{
    if (!doc || page < 0 || page >= doc->numPages())
        return nullptr;
    auto p = doc->page(page);
    if (!p)
        return nullptr;
    holder = p->formFields();
    for (auto &field : holder)
        if (field->id() == id)
            return field.get();
    return nullptr;
}

QJsonArray fields(Poppler::Document *doc, int onlyPage)
{
    QJsonArray out;
    if (!doc)
        return out;
    const int first = onlyPage < 0 ? 0 : onlyPage;
    const int last = onlyPage < 0 ? doc->numPages() - 1 : onlyPage;
    for (int i = first; i <= last && i < doc->numPages(); ++i) {
        auto page = doc->page(i);
        if (!page)
            continue;
        for (auto &field : page->formFields()) {
            if (!field->isVisible())
                continue;
            QJsonObject f{{"page", i},
                          {"id", field->id()},
                          {"name", field->fullyQualifiedName()},
                          {"label", field->uiName()},
                          {"kind", kindOf(field.get())},
                          {"rect", rectJson(field->rect())},
                          {"readOnly", field->isReadOnly()}};
            switch (field->type()) {
            case Poppler::FormField::FormText: {
                auto *text = static_cast<Poppler::FormFieldText *>(field.get());
                f["value"] = text->text();
                f["multiline"] = text->textType() == Poppler::FormFieldText::Multiline;
                f["password"] = text->isPassword();
                f["maxLength"] = text->maximumLength();
                f["fontSize"] = text->getFontSize();
                break;
            }
            case Poppler::FormField::FormButton: {
                auto *button = static_cast<Poppler::FormFieldButton *>(field.get());
                f["checked"] = button->state();
                f["value"] = button->state() ? "on" : "off";
                f["caption"] = button->caption();
                break;
            }
            case Poppler::FormField::FormChoice: {
                auto *choice = static_cast<Poppler::FormFieldChoice *>(field.get());
                QJsonArray choices, current, exports;
                for (const auto &c : choice->choices())
                    choices.append(c);
                for (const auto &pair : choice->choicesWithExportValues())
                    exports.append(pair.second.isEmpty() ? pair.first : pair.second);
                f["exports"] = exports;
                QStringList values;
                for (int index : choice->currentChoices()) {
                    current.append(index);
                    values << choice->choices().value(index);
                }
                f["choices"] = choices;
                f["current"] = current;
                f["editable"] = choice->isEditable();
                f["value"] = choice->isEditable() && !choice->editChoice().isEmpty() ? choice->editChoice()
                                                                                    : values.join(", ");
                break;
            }
            case Poppler::FormField::FormSignature: {
                auto *signature = static_cast<Poppler::FormFieldSignature *>(field.get());
                f["signed"] = signature->signatureType() != Poppler::FormFieldSignature::UnsignedSignature;
                break;
            }
            }
            out.append(f);
        }
    }
    return out;
}

Result setFieldValue(Poppler::Document *doc, const QString &name, const QString &value)
{
    bool found = false;
    for (int i = 0; i < doc->numPages(); ++i) {
        auto page = doc->page(i);
        if (!page)
            continue;
        for (auto &field : page->formFields()) {
            if (field->fullyQualifiedName() != name && field->name() != name)
                continue;
            if (field->isReadOnly())
                return Result::failure(QObject::tr("The field %1 is read-only.").arg(name));
            switch (field->type()) {
            case Poppler::FormField::FormText:
                static_cast<Poppler::FormFieldText *>(field.get())->setText(value);
                found = true;
                break;
            case Poppler::FormField::FormButton: {
                auto *button = static_cast<Poppler::FormFieldButton *>(field.get());
                if (button->buttonType() == Poppler::FormFieldButton::CheckBox) {
                    button->setState(truthy(value));
                    found = true;
                } else if (button->buttonType() == Poppler::FormFieldButton::Radio) {
                    // A radio group shares one name across its widgets; the value
                    // picks a widget by its caption (export value).
                    if (button->caption() == value) {
                        button->setState(true);
                        found = true;
                    }
                }
                break;
            }
            case Poppler::FormField::FormChoice: {
                auto *choice = static_cast<Poppler::FormFieldChoice *>(field.get());
                const auto options = choice->choicesWithExportValues();
                int index = -1;
                for (int c = 0; c < options.size(); ++c)
                    if (options[c].first == value || options[c].second == value)
                        index = c;
                if (index >= 0)
                    choice->setCurrentChoices({index});
                else if (choice->isEditable())
                    choice->setEditChoice(value);
                else
                    return Result::failure(QObject::tr("%1 isn't one of the choices for %2.").arg(value, name));
                found = true;
                break;
            }
            case Poppler::FormField::FormSignature:
                return Result::failure(QObject::tr("%1 is a signature field; sign it instead.").arg(name));
            }
        }
    }
    if (!found)
        return Result::failure(QObject::tr("There is no form field named %1.").arg(name));
    return {};
}

QJsonArray annotations(Poppler::Document *doc, int pageIndex)
{
    QJsonArray out;
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return out;
    const auto list = page->annotations();
    for (int i = 0; i < int(list.size()); ++i) {
        const QString type = annotationType(list[i]->subType());
        if (type.isEmpty())
            continue;
        out.append(QJsonObject{{"index", i},
                               {"type", type},
                               {"name", list[i]->uniqueName()},
                               // A text box (typed on the page), not a sticky note.
                               {"textBox", list[i]->subType() == Poppler::Annotation::AText &&
                                               static_cast<Poppler::TextAnnotation *>(list[i].get())->textType() ==
                                                   Poppler::TextAnnotation::InPlace},
                               {"rect", rectJson(list[i]->boundary())},
                               {"contents", list[i]->contents()},
                               {"author", list[i]->author()}});
    }
    return out;
}

Result addHighlight(Poppler::Document *doc, int pageIndex, const QRectF &rect, const QString &color, const QString &kind)
{
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return error;
    const QSizeF size = page->pageSizeF();

    // Highlight the words under the dragged box, one quad per line, the way
    // a text highlighter does; on a scan with no text, highlight the box. A
    // click (a tiny box) highlights the word under it.
    const bool click = rect.width() < 0.02 && rect.height() < 0.02;
    QList<QRectF> lines;
    for (const auto &box : page->textList()) {
        const QRectF b = box->boundingBox();
        const QRectF word(b.x() / size.width(), b.y() / size.height(), b.width() / size.width(),
                          b.height() / size.height());
        if (click ? !word.contains(rect.center()) : !rect.contains(word.center()))
            continue;
        bool merged = false;
        for (QRectF &line : lines) {
            if (std::abs(line.center().y() - word.center().y()) < word.height() / 2) {
                line = line.united(word);
                merged = true;
                break;
            }
        }
        if (!merged)
            lines << word;
    }
    if (lines.isEmpty() && click)
        return Result::failure(QObject::tr("There's no text there. Drag a box to highlight an area."));
    if (lines.isEmpty())
        lines << rect.normalized();

    auto highlight = std::make_unique<Poppler::HighlightAnnotation>();
    QList<Poppler::HighlightAnnotation::Quad> quads;
    QRectF bounds;
    for (const QRectF &line : lines) {
        Poppler::HighlightAnnotation::Quad quad;
        quad.points[0] = line.topLeft();
        quad.points[1] = line.topRight();
        quad.points[2] = line.bottomRight();
        quad.points[3] = line.bottomLeft();
        quad.capStart = quad.capEnd = false;
        quad.feather = 0.1;
        quads << quad;
        bounds = bounds.united(line);
    }
    highlight->setHighlightType(kind == "underline"   ? Poppler::HighlightAnnotation::Underline
                                : kind == "strikeout" ? Poppler::HighlightAnnotation::StrikeOut
                                : kind == "squiggly"  ? Poppler::HighlightAnnotation::Squiggly
                                                      : Poppler::HighlightAnnotation::Highlight);
    highlight->setHighlightQuads(quads);
    highlight->setBoundary(bounds);
    highlight->setAuthor(authorName());
    highlight->setStyle(styleWith(*highlight, color));
    nameNew(*highlight);
    page->addAnnotation(highlight.get());
    return {};
}

Result addNote(Poppler::Document *doc, int pageIndex, const QPointF &at, const QString &text, const QString &color)
{
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return error;
    const QSizeF size = page->pageSizeF();
    const double w = 20 / size.width(), h = 20 / size.height();
    auto note = std::make_unique<Poppler::TextAnnotation>(Poppler::TextAnnotation::Linked);
    note->setBoundary(QRectF(std::clamp(at.x() - w / 2, 0.0, 1 - w), std::clamp(at.y() - h / 2, 0.0, 1 - h), w, h));
    note->setTextIcon("Comment");
    note->setContents(text);
    note->setAuthor(authorName());
    note->setStyle(styleWith(*note, color));
    nameNew(*note);
    page->addAnnotation(note.get());
    return {};
}

Result addFreeText(Poppler::Document *doc, int pageIndex, const QRectF &rect, const QString &text, const QString &color,
                   double fontSize)
{
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return error;
    auto box = std::make_unique<Poppler::TextAnnotation>(Poppler::TextAnnotation::InPlace);
    box->setBoundary(rect.normalized());
    box->setContents(text);
    box->setTextFont(QFont("Helvetica", qRound(qBound(6.0, fontSize, 72.0))));
    box->setTextColor(QColor(color));
    box->setAuthor(authorName());
    // A free-text box has no fill or border, so it reads like typed text.
    auto style = box->style();
    style.setColor(Qt::transparent);
    style.setWidth(0);
    box->setStyle(style);
    nameNew(*box);
    page->addAnnotation(box.get());
    return {};
}

Result addInk(Poppler::Document *doc, int pageIndex, const QList<QVector<QPointF>> &paths, const QString &color,
              double width)
{
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return error;
    QRectF bounds;
    for (const auto &path : paths)
        for (const auto &point : path)
            bounds = bounds.isNull() ? QRectF(point, QSizeF(0.001, 0.001)) : bounds.united(QRectF(point, QSizeF(0.001, 0.001)));
    if (bounds.isNull())
        return Result::failure(QObject::tr("Nothing was drawn."));
    auto ink = std::make_unique<Poppler::InkAnnotation>();
    ink->setInkPaths(paths);
    ink->setBoundary(bounds.adjusted(-0.005, -0.005, 0.005, 0.005));
    ink->setAuthor(authorName());
    ink->setStyle(styleWith(*ink, color, qBound(0.5, width, 20.0)));
    nameNew(*ink);
    page->addAnnotation(ink.get());
    return {};
}

Result addImageStamp(Poppler::Document *doc, int pageIndex, const QRectF &rect, const QImage &image,
                     const QString &contents)
{
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return error;
    if (image.isNull())
        return Result::failure(QObject::tr("There's no picture to put on the page."));
    auto stamp = std::make_unique<Poppler::StampAnnotation>();
    stamp->setBoundary(rect.normalized());
    stamp->setAuthor(authorName());
    stamp->setContents(contents);
    stamp->setStampCustomImage(image);
    nameNew(*stamp);
    page->addAnnotation(stamp.get());
    return {};
}

Result addShape(Poppler::Document *doc, int pageIndex, const QString &kind, const QPointF &from, const QPointF &to,
                const QString &color, double width)
{
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return error;
    const QRectF box = QRectF(from, to).normalized();
    const double pad = 0.01;
    std::unique_ptr<Poppler::Annotation> shape;
    if (kind == "rectangle" || kind == "ellipse") {
        if (box.width() < 0.002 || box.height() < 0.002)
            return Result::failure(QObject::tr("Drag out the shape."));
        auto geom = std::make_unique<Poppler::GeomAnnotation>();
        geom->setGeomType(kind == "ellipse" ? Poppler::GeomAnnotation::InscribedCircle
                                            : Poppler::GeomAnnotation::InscribedSquare);
        geom->setBoundary(box);
        shape = std::move(geom);
    } else if (kind == "line" || kind == "arrow") {
        if (QLineF(from, to).length() < 0.003)
            return Result::failure(QObject::tr("Drag out the line."));
        auto line = std::make_unique<Poppler::LineAnnotation>(Poppler::LineAnnotation::StraightLine);
        line->setLinePoints({from, to});
        if (kind == "arrow")
            line->setLineEndStyle(Poppler::LineAnnotation::OpenArrow);
        line->setBoundary(box.adjusted(-pad, -pad, pad, pad));
        shape = std::move(line);
    } else {
        return Result::failure(QObject::tr("%1 isn't a shape.").arg(kind));
    }
    shape->setAuthor(authorName());
    shape->setStyle(styleWith(*shape, color, qBound(0.5, width, 20.0)));
    nameNew(*shape);
    page->addAnnotation(shape.get());
    return {};
}

Result prepareReshape(Poppler::Document *doc, int pageIndex, int index, const QRectF &from, const QRectF &to, QString *name)
{
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return error;
    auto list = page->annotations();
    if (index < 0 || index >= int(list.size()))
        return Result::failure(QObject::tr("That annotation is gone."));
    Poppler::Annotation *a = list[index].get();
    if (a->subType() == Poppler::Annotation::AHighlight)
        return Result::failure(QObject::tr("A highlight stays with its text."));
    // Annotations from elsewhere may share a name, or have none; those are
    // named first with AnnotEdit::nameUnnamed. Not here: an existing text
    // box renamed through poppler-qt crashes Poppler 26.10 when it's saved.
    const QString unique = a->uniqueName();
    int same = 0;
    for (const auto &other : list)
        same += !unique.isEmpty() && other->uniqueName() == unique;
    if (unique.isEmpty() || same > 1)
        return Result::failure(QObject::tr("That annotation has no name of its own to find it by."));
    *name = unique;

    const QRectF f = from.normalized();
    const auto map = [&](const QPointF &p) {
        return QPointF(to.x() + (p.x() - f.x()) / std::max(1e-6, f.width()) * to.width(),
                       to.y() + (p.y() - f.y()) / std::max(1e-6, f.height()) * to.height());
    };
    if (a->subType() == Poppler::Annotation::AInk) {
        auto *ink = static_cast<Poppler::InkAnnotation *>(a);
        QList<QVector<QPointF>> paths = ink->inkPaths();
        for (auto &path : paths)
            for (auto &point : path)
                point = map(point);
        ink->setInkPaths(paths);
        // Poppler changes the ink list without marking the annotation for
        // saving; touching its date writes the whole annotation, new points
        // and all.
        ink->setModificationDate(QDateTime::currentDateTime());
    } else if (a->subType() == Poppler::Annotation::ALine) {
        auto *line = static_cast<Poppler::LineAnnotation *>(a);
        QVector<QPointF> points = line->linePoints();
        for (auto &point : points)
            point = map(point);
        line->setLinePoints(points);
        line->setModificationDate(QDateTime::currentDateTime());
    }
    return {};
}

Result removeAnnotation(Poppler::Document *doc, int pageIndex, int index)
{
    Result error;
    auto page = pageAt(doc, pageIndex, &error);
    if (!page)
        return error;
    auto list = page->annotations();
    if (index < 0 || index >= int(list.size()))
        return Result::failure(QObject::tr("That annotation is gone."));
    // Poppler destroys the annotation object it removes, so hand it over.
    page->removeAnnotation(list[index].release());
    return {};
}

static QString signatureStatusText(Poppler::SignatureValidationInfo::SignatureStatus status)
{
    using S = Poppler::SignatureValidationInfo;
    switch (status) {
    case S::SignatureValid: return "valid";
    case S::SignatureInvalid: return "invalid";
    case S::SignatureDigestMismatch: return "modified";
    case S::SignatureDecodingError: return "malformed";
    case S::SignatureNotFound: return "missing";
    case S::SignatureNotVerified: return "unverified";
    default: return "error";
    }
}

static QString certificateStatusText(Poppler::SignatureValidationInfo::CertificateStatus status)
{
    using S = Poppler::SignatureValidationInfo;
    switch (status) {
    case S::CertificateTrusted: return "trusted";
    case S::CertificateUntrustedIssuer: return "untrusted-issuer";
    case S::CertificateUnknownIssuer: return "unknown-issuer";
    case S::CertificateRevoked: return "revoked";
    case S::CertificateExpired: return "expired";
    case S::CertificateNotVerified: return "unverified";
    case S::CertificateVerificationInProgress: return "in-progress";
    default: return "error";
    }
}

QJsonArray signatures(Poppler::Document *doc)
{
    QJsonArray out;
    if (!doc)
        return out;
    for (int i = 0; i < doc->numPages(); ++i) {
        auto page = doc->page(i);
        if (!page)
            continue;
        for (auto &field : page->formFields()) {
            if (field->type() != Poppler::FormField::FormSignature)
                continue;
            auto *signature = static_cast<Poppler::FormFieldSignature *>(field.get());
            QJsonObject s{{"page", i}, {"id", field->id()}, {"name", field->fullyQualifiedName()},
                          {"rect", rectJson(field->rect())}, {"visible", field->isVisible()}};
            if (signature->signatureType() == Poppler::FormFieldSignature::UnsignedSignature) {
                s["signed"] = false;
                out.append(s);
                continue;
            }
            // Offline on purpose: no OCSP and no AIA fetching, so opening a
            // document never contacts the issuer.
            QT_WARNING_PUSH
            QT_WARNING_DISABLE_DEPRECATED
            const auto info = signature->validate(Poppler::FormFieldSignature::ValidateVerifyCertificate |
                                                      Poppler::FormFieldSignature::ValidateWithoutOCSPRevocationCheck,
                                                  QDateTime::currentDateTime());
            QT_WARNING_POP
            const auto cert = info.certificateInfo();
            s["signed"] = true;
            s["signer"] = info.signerName();
            s["signerDN"] = info.signerSubjectDN();
            s["time"] = QDateTime::fromSecsSinceEpoch(info.signingTime()).toString(Qt::ISODate);
            s["timestamp"] = qint64(info.signingTime());
            s["reason"] = info.reason();
            s["location"] = info.location();
            s["status"] = signatureStatusText(info.signatureStatus());
            s["certificate"] = certificateStatusText(info.certificateStatus());
            s["issuer"] = cert.issuerInfo(Poppler::CertificateInfo::CommonName);
            s["coversDocument"] = info.signsTotalDocument();
            out.append(s);
        }
    }
    return out;
}

bool hasSignedSignatures(Poppler::Document *doc)
{
    if (!doc)
        return false;
    for (int i = 0; i < doc->numPages(); ++i) {
        auto page = doc->page(i);
        if (!page)
            continue;
        for (auto &field : page->formFields())
            if (field->type() == Poppler::FormField::FormSignature &&
                static_cast<Poppler::FormFieldSignature *>(field.get())->signatureType() !=
                    Poppler::FormFieldSignature::UnsignedSignature)
                return true;
    }
    return false;
}

QJsonObject info(Poppler::Document *doc, const QString &path)
{
    const auto version = doc->getPdfVersion();
    QString form = "none";
    if (doc->formType() == Poppler::Document::AcroForm)
        form = "acroform";
    else if (doc->formType() == Poppler::Document::XfaForm)
        form = "xfa";
    return {{"file", QFileInfo(path).absoluteFilePath()},
            {"pages", doc->numPages()},
            {"version", QString("%1.%2").arg(version.major).arg(version.minor)},
            {"title", doc->title()},
            {"author", doc->author()},
            {"encrypted", doc->isEncrypted()},
            {"linearized", doc->isLinearized()},
            {"form", form},
            {"fields", fields(doc)},
            {"signatures", signatures(doc)}};
}

QJsonArray search(Poppler::Document *doc, const QString &text)
{
    QJsonArray out;
    if (!doc || text.isEmpty())
        return out;
    for (int i = 0; i < doc->numPages(); ++i) {
        auto page = doc->page(i);
        if (!page)
            continue;
        const QSizeF size = page->pageSizeF();
        for (const QRectF &r : page->search(text, Poppler::Page::IgnoreCase | Poppler::Page::IgnoreDiacritics))
            out.append(QJsonObject{{"page", i},
                                   {"rect", rectJson(QRectF(r.x() / size.width(), r.y() / size.height(),
                                                            r.width() / size.width(), r.height() / size.height()))}});
    }
    return out;
}

} // namespace PdfOps
