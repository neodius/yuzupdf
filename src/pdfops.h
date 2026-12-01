#pragma once

#include <QImage>

// Everything yuzupdf does to a PDF, without a window: loading, saving edits,
// page operations through qpdf, and reading forms and signatures. The GUI, the
// command line, and the tests all go through here.

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>
#include <memory>

namespace Poppler {
class Document;
class FormField;
}

namespace PdfOps {

struct Result {
    bool ok = true;
    QString error;
    QString code; // machine-readable reason, e.g. "bad-pin"
    static Result failure(const QString &message, const QString &code = {}) { return {false, message, code}; }
};

// Loads a PDF. A locked (encrypted) file is unlocked with the password when
// one is given; otherwise *needsPassword is set and nullptr returned.
std::unique_ptr<Poppler::Document> load(const QString &path, const QByteArray &password, QString *error,
                                         bool *needsPassword = nullptr);

// Writes the document, with in-memory edits (form values, annotations), to out.
Result saveWithChanges(Poppler::Document *doc, const QString &out);

// Copies a finished file to its destination atomically: written beside the
// target, flushed, then renamed over it, so a crash never leaves half a PDF.
Result atomicCopy(const QString &from, const QString &to);

// Page operations go through qpdf, which keeps form fields, outlines, and
// encryption intact. Pages are zero-based.
Result deletePages(const QString &in, const QString &out, const QList<int> &pages, const QByteArray &password);
Result rotatePage(const QString &in, const QString &out, int page, int degrees, const QByteArray &password);
Result movePage(const QString &in, const QString &out, int from, int to, const QByteArray &password);
Result insertPdf(const QString &in, const QString &out, const QString &other, int afterPage,
                 const QByteArray &password);

// Form fields. Kinds: text, check, radio, push, choice, signature.
QJsonArray fields(Poppler::Document *doc, int page = -1);
Result setFieldValue(Poppler::Document *doc, const QString &name, const QString &value);
Poppler::FormField *findField(Poppler::Document *doc, int page, int id,
                              std::vector<std::unique_ptr<Poppler::FormField>> &holder);

// Annotations. Rects and points are normalized to the page, (0,0) top left.
QJsonArray annotations(Poppler::Document *doc, int page);
// kind: highlight, underline, strikeout, squiggly
Result addHighlight(Poppler::Document *doc, int page, const QRectF &rect, const QString &color,
                    const QString &kind = "highlight");
Result addNote(Poppler::Document *doc, int page, const QPointF &at, const QString &text, const QString &color);
Result addFreeText(Poppler::Document *doc, int page, const QRectF &rect, const QString &text, const QString &color,
                   double fontSize = 12);
Result addInk(Poppler::Document *doc, int page, const QList<QVector<QPointF>> &paths, const QString &color,
              double width = 2);
// A picture on the page (a plain signature): a stamp annotation that
// draws `image` across `rect` (normalized).
Result addImageStamp(Poppler::Document *doc, int page, const QRectF &rect, const QImage &image,
                     const QString &contents = QString());
// kind: rectangle, ellipse, line, arrow. from and to are the drag's
// corners (or ends, for a line), normalized.
Result addShape(Poppler::Document *doc, int page, const QString &kind, const QPointF &from, const QPointF &to,
                const QString &color, double width = 2);
Result removeAnnotation(Poppler::Document *doc, int page, int index);
// Readies annotation `index` for AnnotEdit::place: returns its unique name
// in *name (run AnnotEdit::nameUnnamed first for annotations from elsewhere,
// which may have none) and, for drawings and lines, moves their points from
// the box `from` to the box `to` (both unrotated, normalized). Kept in
// memory until saved.
Result prepareReshape(Poppler::Document *doc, int page, int index, const QRectF &from, const QRectF &to, QString *name);

// Signatures, validated offline (no OCSP or AIA fetching), so checking a file
// never phones home.
QJsonArray signatures(Poppler::Document *doc);
bool hasSignedSignatures(Poppler::Document *doc);

// A summary for `yuzupdf info`.
QJsonObject info(Poppler::Document *doc, const QString &path);

// Text search across the document; rects normalized per page.
QJsonArray search(Poppler::Document *doc, const QString &text);

QString qpdfPath();

// Runs qpdf with args; the password, when there is one, goes in on stdin.
// With output, what qpdf prints (its JSON, say) is kept there.
Result runQpdf(QStringList args, const QByteArray &password, QByteArray *output = nullptr);

// The number of pages, or -1 when the file can't be read.
int pageCount(const QString &path, const QByteArray &password);

} // namespace PdfOps
