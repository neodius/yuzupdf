#pragma once

// Making new PDFs and the document-wide tools: blank documents, documents
// from pictures, combining, extracting and splitting pages, watermarks,
// headers and footers, Bates numbers, passwords, compression, flattening,
// text recognition, properties, exporting, and printing. Like PdfOps, it
// works on files: each operation reads one file and writes another, so the
// window can keep every step as a version and the command line can run it
// headless.

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <functional>

#include "pdfops.h"

namespace Poppler {
class Document;
}

namespace PdfTools {

using PdfOps::Result;

// ── Paper ───────────────────────────────────────────────────────────────

// Sizes in points: letter, legal, tabloid, a3, a4, a5, executive.
QStringList paperNames();
QSizeF paperSize(const QString &name, bool landscape = false);
// Letter where the locale measures in inches, A4 everywhere else.
QString defaultPaper();

// ── New documents ───────────────────────────────────────────────────────

Result createBlank(const QString &out, const QSizeF &points, int pages);
// One page per picture. paper is a paper name, or "fit" for pages the size
// of each picture (at its resolution, 150 dpi when it records none).
// Pictures are fit inside a half-inch margin, turned with the page to suit.
Result createFromImages(const QString &out, const QStringList &images, const QString &paper = "fit");
// The PDFs one after another. Encrypted inputs need their password removed
// first.
Result combine(const QString &out, const QStringList &pdfs);

// ── Pages ───────────────────────────────────────────────────────────────

// "1-3, 5, 8-z" (z is the last page; "all" or empty is every page) to
// zero-based pages, in the order given.
QList<int> parsePages(const QString &spec, int count, QString *error);
// A blank page after afterPage (-1: first), the size of the page beside it.
Result insertBlankPage(const QString &in, const QString &out, int afterPage, const QSizeF &points,
                       const QByteArray &password);
Result duplicatePage(const QString &in, const QString &out, int page, const QByteArray &password);
// The pages, as a new unencrypted PDF.
Result extractPages(const QString &in, const QString &out, const QList<int> &pages, const QByteArray &password);
// Every `every` pages into its own file in folder, named base-1.pdf, base-2.pdf...
Result split(const QString &in, const QString &folder, const QString &base, int every, const QByteArray &password,
             QStringList *written = nullptr);

// ── Marks drawn into the page contents ──────────────────────────────────

struct Watermark {
    QString text;
    QString color = "#E5484D";
    double opacity = 0.25;
    double fontSize = 0; // 0: as large as fits across the page
    double angle = 45;   // degrees, counterclockwise
    bool behind = false; // under the page's content instead of over it
    QPointF offset;      // of its middle from the page's, in fractions of the page
    QList<int> pages;    // empty: every page
};
// Where a watermark lands on a page of `size` points: the font size used,
// the text's unrotated size, and its middle.
struct WatermarkLayout {
    double fontSize;
    QSizeF block;
    QPointF centre;
};
WatermarkLayout layoutWatermark(const Watermark &mark, const QSizeF &size);
// Fails with code "hidden" when behind is set and the page's own content
// (an opaque background, say) would cover the watermark completely.
Result watermark(const QString &in, const QString &out, const Watermark &mark, const QByteArray &password);
QJsonObject watermarkSettings(const Watermark &mark);

// Six slots of text around the margins. In each, {page} is the page number
// (counting from startNumber), {pages} the page count, {date} today,
// {file} the file name, and {bates} the Bates number.
struct HeaderFooter {
    QString kind = "headerFooter"; // or "bates": kept apart, as Acrobat does
    QString topLeft, topCenter, topRight, bottomLeft, bottomCenter, bottomRight;
    double fontSize = 10;
    QString color = "#000000";
    double margin = 36; // points from the edge to the text
    int startNumber = 1;
    QString batesPrefix, batesSuffix;
    int batesStart = 1;
    int batesDigits = 6;
    QString fileName;
    QDate date = QDate::currentDate();
    QList<int> pages; // empty: every page
};
// The text a slot gets on the nth marked page (zero-based) of `count`.
QString expandSlot(const QString &slot, const HeaderFooter &spec, int pageIndex, int nth, int count);
Result headerFooter(const QString &in, const QString &out, const HeaderFooter &spec, const QByteArray &password);
QJsonObject headerFooterSettings(const HeaderFooter &spec);

// Every mark drawn by watermark() and headerFooter() is tagged in the file
// with its kind (watermark, headerFooter, bates) and the settings it was
// made with, so it can be found, edited, and removed later without
// touching the rest of the page.
struct Mark {
    QString kind;
    QJsonObject settings; // as the *Settings functions give them
    int pages = 0;        // how many pages carry it
};
QList<Mark> marks(const QString &path, const QByteArray &password);
// Removes the marks of a kind (every kind when empty) from every page.
Result removeMarks(const QString &in, const QString &out, const QByteArray &password, const QString &kind,
                   int *removed = nullptr);

// ── Security ────────────────────────────────────────────────────────────

struct Protection {
    QByteArray openPassword;        // needed to open; empty: anyone can open
    QByteArray permissionsPassword; // needed to lift the restrictions
    bool print = true;
    bool copy = true;
    bool edit = true;     // change pages and contents
    bool annotate = true; // comment and fill forms
};
// AES-256. Fails without an open password or a restriction, since there'd
// be nothing to protect.
Result protect(const QString &in, const QString &out, const Protection &protection, const QByteArray &password);
Result unprotect(const QString &in, const QString &out, const QByteArray &password);

// ── Optimizing ──────────────────────────────────────────────────────────

// Recompresses every stream and packs objects; with images, Ghostscript (if
// installed) also resamples pictures to 150 dpi, which is where most of a
// scan's size is. Keeps the smaller result.
Result compress(const QString &in, const QString &out, const QByteArray &password, bool images = false);
bool canCompressImages();
// Annotations and form fields become part of the page.
Result flatten(const QString &in, const QString &out, const QByteArray &password);

// ── Text recognition ────────────────────────────────────────────────────

bool canRecognizeText();
QStringList recognitionLanguages();
// Adds an invisible text layer to every page that has no text of its own,
// read by Tesseract, so scans can be searched, selected, and copied. The
// page itself is unchanged. progress(done, total) is called per page.
Result recognizeText(const QString &in, const QString &out, const QByteArray &password, const QString &language,
                     const std::function<void(int, int)> &progress = {}, int *recognized = nullptr);

// ── Properties ──────────────────────────────────────────────────────────

QJsonObject properties(Poppler::Document *doc, const QString &path);
// Keys: title, author, subject, keywords. Kept in memory until saved.
Result setProperties(Poppler::Document *doc, const QJsonObject &values);

// ── Exporting and printing ──────────────────────────────────────────────

QString text(Poppler::Document *doc, const QList<int> &pages = {});
// Each page as a PNG in folder, base-1.png, base-2.png...
Result exportImages(Poppler::Document *doc, const QString &folder, const QString &base, int dpi,
                    const QList<int> &pages = {}, QStringList *written = nullptr);

struct Printer {
    QString name;
    bool isDefault = false;
};
QList<Printer> printers();
// Sends the file to CUPS with lp. pages is lp's range syntax ("1-3,5").
Result print(const QString &path, const QString &printer, int copies, const QString &pages, bool twoSided);

} // namespace PdfTools
