// Headless commands, following Hype's src/cli.cpp pattern.
#include "cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <cstdio>
#include <poppler-qt6.h>

#include "pdfops.h"
#include "pdftools.h"
#include "signfield.h"
#include <functional>
#include "signaturelooks.h"
#include "signer.h"
#include "xfa.h"
#include "xfaengine.h"
#include "updater.h"
#include <QProcess>
#include <QStandardPaths>

namespace Cli {

namespace {

const QStringList commands{"info", "verify", "fill", "certs", "sign", "pages", "skill", "update-check", "help", "--help", "-h",
                           "--version", "new", "combine", "images", "extract", "split", "watermark", "stamp", "protect",
                           "marks", "unmark", "unprotect", "compress", "flatten", "ocr", "props", "text", "unsign"};

struct Args {
    QStringList positional;
    QHash<QString, QString> options;
    QSet<QString> flags;
    bool json = false;

    bool has(const QString &flag) const { return flags.contains(flag); }
    QString option(const QString &name) const { return options.value(name); }
};

// Options that take a value; everything else starting with -- is a flag.
const QSet<QString> valued{"--field", "--page", "--rect", "--cert", "--reason", "--location", "--look", "--delete",
                           "--rotate", "--move", "--insert", "--paper", "--pages", "--text", "--color", "--opacity",
                           "--angle", "--font-size", "--top-left", "--top-center", "--top-right", "--bottom-left",
                           "--bottom-center", "--bottom-right", "--margin", "--start", "--bates-prefix",
                           "--bates-suffix", "--bates-start", "--bates-digits", "--every", "--lang", "--title",
                           "--author", "--subject", "--keywords", "--dpi", "--kind"};

Args parse(const QStringList &raw)
{
    Args args;
    for (int i = 0; i < raw.size(); ++i) {
        const QString a = raw[i];
        if (a.startsWith("--") && a.contains('=')) {
            args.options.insert(a.section('=', 0, 0), a.section('=', 1));
        } else if (valued.contains(a) && i + 1 < raw.size()) {
            args.options.insert(a, raw[++i]);
        } else if (a.startsWith("--")) {
            args.flags.insert(a);
        } else {
            args.positional << a;
        }
    }
    args.json = args.has("--json");
    return args;
}

QTextStream &out()
{
    static QTextStream stream(stdout);
    return stream;
}

QTextStream &err()
{
    static QTextStream stream(stderr);
    return stream;
}

int fail(const Args &args, const QString &message)
{
    if (args.json)
        out() << QJsonDocument(QJsonObject{{"ok", false}, {"error", message}}).toJson(QJsonDocument::Compact) << "\n";
    err() << "yuzupdf: " << message << "\n";
    out().flush();
    err().flush();
    return 1;
}

int succeed(const Args &args, QJsonObject result, const QString &text)
{
    if (args.json) {
        result.insert("ok", true);
        out() << QJsonDocument(result).toJson(QJsonDocument::Indented);
    } else if (!text.isEmpty()) {
        out() << text << (text.endsWith('\n') ? "" : "\n");
    }
    out().flush();
    return 0;
}

QStringList stdinLines()
{
    static QStringList lines;
    static bool read = false;
    if (!read) {
        read = true;
        QFile in;
        if (in.open(stdin, QIODevice::ReadOnly))
            lines = QString::fromUtf8(in.readAll()).split('\n');
    }
    return lines;
}

QString usage()
{
    return QStringLiteral(
        "yuzupdf — view, fill, annotate, and CAC/PIV-sign PDFs\n"
        "\n"
        "  yuzupdf [open] [FILE.pdf]          open the window\n"
        "  yuzupdf info FILE [--json]          pages, version, form fields, signatures\n"
        "  yuzupdf verify FILE [--json]        check signatures (offline); exit 1 unless all valid\n"
        "  yuzupdf fill IN OUT NAME=VALUE...   fill form fields (checkboxes take yes/no)\n"
        "  yuzupdf pages IN OUT --delete 2,5 | --rotate 3:90 | --move 4:1 | --insert other.pdf:2\n"
        "  yuzupdf certs [--json]              card reader status and signing certificates\n"
        "  yuzupdf sign IN OUT --pin-stdin [--field NAME | --page N --rect X,Y,W,H | --invisible]\n"
        "                     [--cert NICKNAME] [--reason TEXT] [--location TEXT] [--look typed|drawn|image]\n"
        "\n"
        "Creating and organizing:\n"
        "  yuzupdf new OUT [--paper letter|legal|tabloid|executive|a3|a4|a5] [--landscape] [--pages N]\n"
        "  yuzupdf images OUT PICTURE... [--paper fit|letter|a4|...]   one picture per page\n"
        "  yuzupdf combine OUT IN1 IN2...      join PDFs in order\n"
        "  yuzupdf extract IN OUT --pages 1-3,5\n"
        "  yuzupdf split IN FOLDER [--every N]   FOLDER/IN-1.pdf, IN-2.pdf...\n"
        "Marking pages (drawn into the page):\n"
        "  yuzupdf watermark IN OUT --text TEXT [--color #rrggbb] [--opacity 0.25] [--angle 45] [--font-size PT]\n"
        "                     [--behind] [--pages 1-3]\n"
        "  yuzupdf stamp IN OUT [--top-left|--top-center|--top-right|--bottom-left|--bottom-center|--bottom-right TEXT]\n"
        "                     [--font-size 10] [--margin 36] [--start 1] [--bates-prefix P] [--bates-start N]\n"
        "                     [--bates-digits 6] [--pages 2-z]\n"
        "                     [--bates]   (kept apart from the header and footer, as Acrobat does)\n"
        "                     TEXT takes {page} {pages} {date} {file} {bates}\n"
        "                     a watermark, header and footer, or Bates numbers replaces the one there\n"
        "  yuzupdf marks FILE                  the watermark, header and footer, and Bates numbers on it\n"
        "  yuzupdf unmark IN OUT [--kind watermark|headerFooter|bates]   remove them (all without --kind)\n"
        "Document:\n"
        "  yuzupdf protect IN OUT --passwords-stdin [--no-print] [--no-copy] [--no-edit] [--no-annotate]\n"
        "                     stdin: the password to open (may be empty), then one to lift restrictions\n"
        "  yuzupdf unprotect IN OUT --password-stdin\n"
        "  yuzupdf compress IN OUT [--images]  repack; --images also resamples pictures (Ghostscript)\n"
        "  yuzupdf flatten IN OUT              comments and form fields become part of the page\n"
        "  yuzupdf ocr IN OUT [--lang eng]     add searchable text to scanned pages (Tesseract)\n"
        "  yuzupdf props FILE [OUT --title T --author A --subject S --keywords K]\n"
        "  yuzupdf text FILE [--pages 1-3]     print the text\n"
        "  yuzupdf unsign IN OUT [--field NAME]... [--remove-field]   clear signatures (all without --field)\n"
        "\n"
        "  yuzupdf skill install               install the agent skill for these commands\n"
        "  yuzupdf update-check [--notify]     is this build current? (exit 10 when not; bin/update fixes it)\n"
        "\n"
        "Pages are 1-based. --rect is in points from the top-left corner of the page.\n"
        "--look draws the signature saved in the window (Sign, then Set up) beside the details.\n"
        "Add --password-stdin to read an encrypted PDF's password from stdin (after the PIN when signing).\n"
        "Every command takes --json and exits 0 on success, 1 on failure, with errors on stderr.\n");
}

QByteArray documentPassword(const Args &args, int line = 0)
{
    return args.has("--password-stdin") ? stdinLines().value(line).toUtf8() : QByteArray();
}

std::unique_ptr<Poppler::Document> open(const Args &args, const QString &path, QString *error, int passwordLine = 0)
{
    return PdfOps::load(path, documentPassword(args, passwordLine), error);
}

int info(const Args &args)
{
    if (args.positional.size() < 2)
        return fail(args, "usage: yuzupdf info FILE");
    Signer::ensureReady(); // signatures are checked against YuzuPDF's own NSS database
    QString error;
    auto doc = open(args, args.positional[1], &error);
    if (!doc)
        return fail(args, error);
    const QJsonObject result = PdfOps::info(doc.get(), args.positional[1]);
    QString text;
    QTextStream t(&text);
    t << result["file"].toString() << "\n"
      << "PDF " << result["version"].toString() << ", " << result["pages"].toInt() << " pages"
      << (result["encrypted"].toBool() ? ", encrypted" : "") << "\n";
    QJsonObject json = result;
    const bool dynamic = result["form"].toString() == "xfa"
                         && Xfa::kind(args.positional[1], documentPassword(args)) == Xfa::Kind::Dynamic;
    if (result["form"].toString() == "xfa")
        t << "Form: " << (dynamic ? "dynamic" : "static") << " XFA\n";
    QSet<QString> signedNames;
    for (const auto &value : result["fields"].toArray())
        if (value.toObject()["signed"].toBool())
            signedNames.insert(value.toObject()["name"].toString());
    // A dynamic form's own signature fields, as laid out; signing one adds
    // the AcroForm field listed below it.
    if (dynamic) {
        QJsonArray boxes;
        for (const auto &f : XfaEngine::signatureFields(args.positional[1], documentPassword(args))) {
            const bool isSigned = signedNames.contains(f.name);
            boxes.append(QJsonObject{{"name", f.name}, {"page", f.page}, {"signed", isSigned},
                                     {"rect", QJsonObject{{"x", f.rect.x()}, {"y", f.rect.y()},
                                                          {"w", f.rect.width()}, {"h", f.rect.height()}}}});
            t << "  [xfa signature] " << f.name << " (page " << f.page + 1 << ")" << (isSigned ? " signed" : " empty") << "\n";
        }
        json["xfaSignatureFields"] = boxes;
    }
    for (const auto &value : result["fields"].toArray()) {
        const auto f = value.toObject();
        t << "  [" << f["kind"].toString() << "] " << f["name"].toString() << " (page " << f["page"].toInt() + 1 << ")";
        if (f["kind"].toString() == "signature")
            t << (f["signed"].toBool() ? " signed" : " empty");
        else if (!f["value"].toString().isEmpty())
            t << " = " << f["value"].toString();
        if (f["kind"].toString() == "choice") {
            QStringList choices;
            for (const auto &c : f["choices"].toArray())
                choices << c.toString();
            t << "  {" << choices.join(" | ") << "}";
        }
        t << "\n";
    }
    t.flush();
    return succeed(args, json, text);
}

int verify(const Args &args)
{
    if (args.positional.size() < 2)
        return fail(args, "usage: yuzupdf verify FILE");
    Signer::ensureReady();
    QString error;
    auto doc = open(args, args.positional[1], &error);
    if (!doc)
        return fail(args, error);
    QJsonArray signatures;
    bool allValid = true;
    QString text;
    for (const auto &value : PdfOps::signatures(doc.get())) {
        const auto s = value.toObject();
        if (!s["signed"].toBool())
            continue;
        signatures.append(s);
        if (s["status"].toString() != "valid")
            allValid = false;
        text += QString("%1: %2, signed by %3 at %4, certificate %5%6\n")
                    .arg(s["name"].toString(), s["status"].toString(), s["signer"].toString(), s["time"].toString(),
                         s["certificate"].toString(),
                         s["coversDocument"].toBool() ? "" : ", changed after signing");
    }
    if (signatures.isEmpty())
        text = "No signatures.\n";
    const QJsonObject result{{"signatures", signatures}, {"valid", allValid && !signatures.isEmpty()}};
    if (!allValid || signatures.isEmpty()) {
        if (args.json)
            out() << QJsonDocument(QJsonObject{{"ok", false}, {"signatures", signatures}, {"valid", false}}).toJson();
        else
            out() << text;
        out().flush();
        err() << "yuzupdf: " << (signatures.isEmpty() ? "no signatures" : "not every signature is valid") << "\n";
        return 1;
    }
    return succeed(args, result, text);
}

int fill(const Args &args)
{
    if (args.positional.size() < 4)
        return fail(args, "usage: yuzupdf fill IN OUT NAME=VALUE...");
    QString error;
    auto doc = open(args, args.positional[1], &error);
    if (!doc)
        return fail(args, error);
    QJsonArray filled;
    for (const QString &pair : args.positional.mid(3)) {
        if (!pair.contains('='))
            return fail(args, QString("%1 isn't NAME=VALUE").arg(pair));
        const auto result = PdfOps::setFieldValue(doc.get(), pair.section('=', 0, 0), pair.section('=', 1));
        if (!result.ok)
            return fail(args, result.error);
        filled.append(pair.section('=', 0, 0));
    }
    QTemporaryDir dir;
    const QString temp = dir.filePath("filled.pdf"), synced = dir.filePath("synced.pdf");
    auto saved = PdfOps::saveWithChanges(doc.get(), temp);
    // Static XFA forms get the values in their XFA data too, for Acrobat.
    if (saved.ok)
        saved = Xfa::syncStatic(temp, synced, documentPassword(args));
    if (saved.ok)
        saved = PdfOps::atomicCopy(synced, args.positional[2]);
    if (!saved.ok)
        return fail(args, saved.error);
    return succeed(args, {{"output", QFileInfo(args.positional[2]).absoluteFilePath()}, {"filled", filled}},
                   QString("Wrote %1").arg(args.positional[2]));
}

int pages(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf pages IN OUT --delete 2,5 | --rotate 3:90 | --move 4:1 | --insert FILE:AFTER");
    const QString in = args.positional[1], target = args.positional[2];
    const QByteArray password = documentPassword(args);
    QTemporaryDir dir;
    const QString temp = dir.filePath("pages.pdf");
    PdfOps::Result result = PdfOps::Result::failure("Give one of --delete, --rotate, --move, or --insert.");
    if (args.options.contains("--delete")) {
        QList<int> list;
        for (const QString &p : args.option("--delete").split(',', Qt::SkipEmptyParts))
            list << p.toInt() - 1;
        result = PdfOps::deletePages(in, temp, list, password);
    } else if (args.options.contains("--rotate")) {
        const QStringList parts = args.option("--rotate").split(':');
        result = PdfOps::rotatePage(in, temp, parts.value(0).toInt() - 1, parts.value(1, "90").toInt(), password);
    } else if (args.options.contains("--move")) {
        const QStringList parts = args.option("--move").split(':');
        result = PdfOps::movePage(in, temp, parts.value(0).toInt() - 1, parts.value(1).toInt() - 1, password);
    } else if (args.options.contains("--insert")) {
        const QString spec = args.option("--insert");
        const int colon = spec.lastIndexOf(':');
        const QString file = colon > 0 ? spec.left(colon) : spec;
        const int after = colon > 0 ? spec.mid(colon + 1).toInt() : 1 << 30;
        result = PdfOps::insertPdf(in, temp, file, after - 1, password);
    }
    if (result.ok)
        result = PdfOps::atomicCopy(temp, target);
    if (!result.ok)
        return fail(args, result.error);
    return succeed(args, {{"output", QFileInfo(target).absoluteFilePath()}}, QString("Wrote %1").arg(target));
}

// Runs a file operation into a temporary file and moves the result to
// target atomically, so a failure never leaves half a PDF behind.
int writeVia(const Args &args, const QString &target,
             const std::function<PdfOps::Result(const QString &temp)> &operation,
             const std::function<QJsonObject()> &extra = {}, const QString &text = {})
{
    QTemporaryDir dir;
    const QString temp = dir.filePath("out.pdf");
    auto result = operation(temp);
    if (result.ok)
        result = PdfOps::atomicCopy(temp, target);
    if (!result.ok)
        return fail(args, result.error);
    QJsonObject json = extra ? extra() : QJsonObject();
    json.insert("output", QFileInfo(target).absoluteFilePath());
    return succeed(args, json, text.isEmpty() ? QString("Wrote %1").arg(target) : text);
}

QList<int> pagesOption(const Args &args, const QString &file, const QByteArray &password, QString *error)
{
    if (!args.options.contains("--pages"))
        return {};
    return PdfTools::parsePages(args.option("--pages"), PdfOps::pageCount(file, password), error);
}

int newDocument(const Args &args)
{
    if (args.positional.size() < 2)
        return fail(args, "usage: yuzupdf new OUT [--paper NAME] [--landscape] [--pages N]");
    const QString paper = args.options.value("--paper", PdfTools::defaultPaper());
    const QSizeF size = PdfTools::paperSize(paper, args.has("--landscape"));
    if (size.isEmpty())
        return fail(args, QString("%1 isn't a paper size (%2)").arg(paper, PdfTools::paperNames().join(", ")));
    const int count = args.options.value("--pages", "1").toInt();
    return writeVia(args, args.positional[1], [&](const QString &temp) { return PdfTools::createBlank(temp, size, count); });
}

int images(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf images OUT PICTURE... [--paper fit|NAME]");
    const QString paper = args.options.value("--paper", "fit");
    return writeVia(args, args.positional[1],
                    [&](const QString &temp) { return PdfTools::createFromImages(temp, args.positional.mid(2), paper); });
}

int combineFiles(const Args &args)
{
    if (args.positional.size() < 4)
        return fail(args, "usage: yuzupdf combine OUT IN1 IN2...");
    return writeVia(args, args.positional[1],
                    [&](const QString &temp) { return PdfTools::combine(temp, args.positional.mid(2)); });
}

int extract(const Args &args)
{
    if (args.positional.size() < 3 || !args.options.contains("--pages"))
        return fail(args, "usage: yuzupdf extract IN OUT --pages 1-3,5");
    const QByteArray password = documentPassword(args);
    QString error;
    const QList<int> list = pagesOption(args, args.positional[1], password, &error);
    if (list.isEmpty())
        return fail(args, error);
    return writeVia(args, args.positional[2],
                    [&](const QString &temp) { return PdfTools::extractPages(args.positional[1], temp, list, password); });
}

int splitFile(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf split IN FOLDER [--every N]");
    QStringList written;
    const auto result = PdfTools::split(args.positional[1], args.positional[2], QFileInfo(args.positional[1]).completeBaseName(),
                                        args.options.value("--every", "1").toInt(), documentPassword(args), &written);
    if (!result.ok)
        return fail(args, result.error);
    return succeed(args, {{"files", QJsonArray::fromStringList(written)}}, written.join('\n'));
}

// A mark of a kind already there is taken off before the new one goes on.
PdfOps::Result replacingMark(const QString &in, const QString &out, const QByteArray &password, const QString &kind,
                             const std::function<PdfOps::Result(const QString &, const QString &)> &add)
{
    bool there = false;
    for (const auto &m : PdfTools::marks(in, password))
        there = there || m.kind == kind;
    if (!there)
        return add(in, out);
    QTemporaryDir dir;
    const QString cleared = dir.filePath("cleared.pdf");
    auto result = PdfTools::removeMarks(in, cleared, password, kind);
    return result.ok ? add(cleared, out) : result;
}

int marksOf(const Args &args)
{
    if (args.positional.size() < 2)
        return fail(args, "usage: yuzupdf marks FILE");
    QJsonArray list;
    QString text;
    for (const auto &m : PdfTools::marks(args.positional[1], documentPassword(args))) {
        list.append(QJsonObject{{"kind", m.kind}, {"pages", m.pages}, {"settings", m.settings}});
        text += QString("%1 on %2 page(s): %3\n").arg(m.kind).arg(m.pages)
                    .arg(QString::fromUtf8(QJsonDocument(m.settings).toJson(QJsonDocument::Compact)));
    }
    return succeed(args, {{"marks", list}}, text.isEmpty() ? QString("No watermark, header and footer, or Bates numbers.") : text);
}

int unmark(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf unmark IN OUT [--kind watermark|headerFooter|bates]");
    const QByteArray password = documentPassword(args);
    int removed = 0;
    return writeVia(args, args.positional[2], [&](const QString &temp) {
        return PdfTools::removeMarks(args.positional[1], temp, password, args.option("--kind"), &removed);
    }, [&] { return QJsonObject{{"pages", removed}}; });
}

int watermark(const Args &args)
{
    if (args.positional.size() < 3 || !args.options.contains("--text"))
        return fail(args, "usage: yuzupdf watermark IN OUT --text TEXT [--color] [--opacity] [--angle] [--font-size] [--behind] [--pages]");
    const QByteArray password = documentPassword(args);
    PdfTools::Watermark mark;
    mark.text = args.option("--text").replace("\\n", "\n");
    mark.color = args.options.value("--color", mark.color);
    mark.opacity = args.options.value("--opacity", "0.25").toDouble();
    mark.angle = args.options.value("--angle", "45").toDouble();
    mark.fontSize = args.options.value("--font-size", "0").toDouble();
    mark.behind = args.has("--behind");
    QString error;
    mark.pages = pagesOption(args, args.positional[1], password, &error);
    if (!error.isEmpty())
        return fail(args, error);
    return writeVia(args, args.positional[2], [&](const QString &temp) {
        return replacingMark(args.positional[1], temp, password, "watermark",
                             [&](const QString &from, const QString &to) { return PdfTools::watermark(from, to, mark, password); });
    });
}

int stamp(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf stamp IN OUT --bottom-center \"Page {page} of {pages}\" ...");
    const QByteArray password = documentPassword(args);
    PdfTools::HeaderFooter spec;
    spec.topLeft = args.option("--top-left");
    spec.topCenter = args.option("--top-center");
    spec.topRight = args.option("--top-right");
    spec.bottomLeft = args.option("--bottom-left");
    spec.bottomCenter = args.option("--bottom-center");
    spec.bottomRight = args.option("--bottom-right");
    spec.fontSize = args.options.value("--font-size", "10").toDouble();
    spec.color = args.options.value("--color", spec.color);
    spec.margin = args.options.value("--margin", "36").toDouble();
    spec.startNumber = args.options.value("--start", "1").toInt();
    spec.batesPrefix = args.option("--bates-prefix");
    spec.batesSuffix = args.option("--bates-suffix");
    spec.batesStart = args.options.value("--bates-start", "1").toInt();
    spec.batesDigits = args.options.value("--bates-digits", "6").toInt();
    spec.fileName = QFileInfo(args.positional[1]).fileName();
    spec.kind = args.has("--bates") ? "bates" : "headerFooter";
    QString error;
    spec.pages = pagesOption(args, args.positional[1], password, &error);
    if (!error.isEmpty())
        return fail(args, error);
    return writeVia(args, args.positional[2], [&](const QString &temp) {
        return replacingMark(args.positional[1], temp, password, spec.kind,
                             [&](const QString &from, const QString &to) { return PdfTools::headerFooter(from, to, spec, password); });
    });
}

int protect(const Args &args)
{
    if (args.positional.size() < 3 || !args.has("--passwords-stdin"))
        return fail(args, "usage: yuzupdf protect IN OUT --passwords-stdin [--no-print] [--no-copy] [--no-edit] [--no-annotate]");
    const QByteArray password = documentPassword(args);
    const int first = args.has("--password-stdin") ? 1 : 0;
    PdfTools::Protection protection;
    protection.openPassword = stdinLines().value(first).toUtf8();
    protection.permissionsPassword = stdinLines().value(first + 1).toUtf8();
    protection.print = !args.has("--no-print");
    protection.copy = !args.has("--no-copy");
    protection.edit = !args.has("--no-edit");
    protection.annotate = !args.has("--no-annotate");
    return writeVia(args, args.positional[2],
                    [&](const QString &temp) { return PdfTools::protect(args.positional[1], temp, protection, password); });
}

int unprotect(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf unprotect IN OUT [--password-stdin]");
    const QByteArray password = documentPassword(args);
    return writeVia(args, args.positional[2],
                    [&](const QString &temp) { return PdfTools::unprotect(args.positional[1], temp, password); });
}

int compress(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf compress IN OUT [--images]");
    const QByteArray password = documentPassword(args);
    const qint64 before = QFileInfo(args.positional[1]).size();
    QTemporaryDir dir;
    const QString temp = dir.filePath("out.pdf");
    auto result = PdfTools::compress(args.positional[1], temp, password, args.has("--images"));
    const qint64 after = QFileInfo(temp).size();
    if (result.ok)
        result = PdfOps::atomicCopy(temp, args.positional[2]);
    if (!result.ok)
        return fail(args, result.error);
    return succeed(args, {{"output", QFileInfo(args.positional[2]).absoluteFilePath()}, {"before", before}, {"after", after}},
                   QString("Wrote %1 (%2 -> %3 bytes)").arg(args.positional[2]).arg(before).arg(after));
}

int flatten(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf flatten IN OUT");
    const QByteArray password = documentPassword(args);
    return writeVia(args, args.positional[2],
                    [&](const QString &temp) { return PdfTools::flatten(args.positional[1], temp, password); });
}

int ocr(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf ocr IN OUT [--lang eng]");
    const QByteArray password = documentPassword(args);
    int recognized = 0;
    return writeVia(
        args, args.positional[2],
        [&](const QString &temp) {
            return PdfTools::recognizeText(args.positional[1], temp, password, args.options.value("--lang", "eng"),
                                           [&](int done, int total) {
                                               if (!args.json && done < total)
                                                   err() << "page " << done + 1 << " of " << total << "\r", err().flush();
                                           },
                                           &recognized);
        },
        [&] { return QJsonObject{{"recognized", recognized}}; });
}

int props(const Args &args)
{
    if (args.positional.size() < 2)
        return fail(args, "usage: yuzupdf props FILE [OUT --title T --author A --subject S --keywords K]");
    QString error;
    auto doc = open(args, args.positional[1], &error);
    if (!doc)
        return fail(args, error);
    if (args.positional.size() < 3) {
        const QJsonObject p = PdfTools::properties(doc.get(), args.positional[1]);
        QString text;
        for (const QString &key : p.keys())
            text += QString("%1: %2\n").arg(key, p[key].toVariant().toString());
        return succeed(args, p, text);
    }
    QJsonObject values;
    for (const QString &key : {QString("title"), QString("author"), QString("subject"), QString("keywords")})
        if (args.options.contains("--" + key))
            values[key] = args.option("--" + key);
    auto result = PdfTools::setProperties(doc.get(), values);
    if (!result.ok)
        return fail(args, result.error);
    return writeVia(args, args.positional[2], [&](const QString &temp) { return PdfOps::saveWithChanges(doc.get(), temp); });
}

int text(const Args &args)
{
    if (args.positional.size() < 2)
        return fail(args, "usage: yuzupdf text FILE [--pages 1-3]");
    QString error;
    auto doc = open(args, args.positional[1], &error);
    if (!doc)
        return fail(args, error);
    const QList<int> list = pagesOption(args, args.positional[1], documentPassword(args), &error);
    if (!error.isEmpty())
        return fail(args, error);
    const QString t = PdfTools::text(doc.get(), list);
    return succeed(args, {{"text", t}}, t);
}

int unsign(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf unsign IN OUT [--field NAME] [--remove-field]");
    const QByteArray password = documentPassword(args);
    QStringList names;
    // --field may repeat; the parser keeps the last, so read them all here.
    for (int i = 0; i + 1 < QCoreApplication::arguments().size(); ++i)
        if (QCoreApplication::arguments()[i] == "--field")
            names << QCoreApplication::arguments()[i + 1];
    if (names.isEmpty() && args.options.contains("--field"))
        names << args.option("--field");
    int cleared = 0;
    return writeVia(args, args.positional[2], [&](const QString &temp) {
        return clearSignatures(args.positional[1], temp, password, names, args.has("--remove-field"), &cleared);
    }, [&] { return QJsonObject{{"cleared", cleared}}; });
}

QString cardText(const Signer::CardStatus &status)
{
    if (status.state == "no-tool")
        return "OpenSC isn't installed (install opensc, pcsc-lite, and the CCID driver from your distribution's packages).";
    if (status.state == "no-service")
        return "The smart card service isn't running (sudo systemctl enable --now pcscd.socket).";
    if (status.state == "no-reader")
        return "No smart card reader is connected.";
    if (status.state == "no-card")
        return QString("Insert your card into %1.").arg(status.reader);
    return QString("Card present in %1.").arg(status.reader);
}

int certs(const Args &args)
{
    const auto status = Signer::cardStatus();
    const auto ready = Signer::ensureReady();
    if (!ready.ok)
        return fail(args, ready.error);
    const auto list = Signer::certificates();
    const int preferred = Signer::preferredCertificate(list);
    QJsonArray array;
    QString text = cardText(status) + "\n";
    for (int i = 0; i < list.size(); ++i) {
        const auto &c = list[i];
        array.append(QJsonObject{{"nickname", c.nickname}, {"commonName", c.commonName}, {"purpose", c.purpose},
                                 {"issuer", c.issuer}, {"email", c.email},
                                 {"validTo", c.validTo.toString(Qt::ISODate)}, {"expired", c.expired()},
                                 {"signing", c.signing}, {"onCard", c.onCard}, {"preferred", i == preferred}});
        text += QString("%1 %2\n    %3, issued by %4, valid until %5%6\n")
                    .arg(i == preferred ? "*" : " ", c.nickname, c.commonName, c.issuer,
                         c.validTo.date().toString(Qt::ISODate), c.expired() ? " (EXPIRED)" : "");
    }
    if (list.isEmpty())
        text += "No signing certificates found.\n";
    return succeed(args, {{"card", QJsonObject{{"state", status.state}, {"reader", status.reader}}},
                          {"certificates", array}},
                   text);
}

int sign(const Args &args)
{
    if (args.positional.size() < 3)
        return fail(args, "usage: yuzupdf sign IN OUT --pin-stdin [--field NAME | --page N --rect X,Y,W,H | --invisible]");
    if (!args.has("--pin-stdin"))
        return fail(args, "the PIN is read from stdin only; pass --pin-stdin");
    const auto ready = Signer::ensureReady();
    if (!ready.ok)
        return fail(args, ready.error);

    const auto list = Signer::certificates();
    if (list.isEmpty()) {
        const auto status = Signer::cardStatus();
        return fail(args, status.state == "ready" ? QString("No signing certificate was found on the card.")
                                                  : cardText(status));
    }
    int chosen = Signer::preferredCertificate(list);
    if (args.options.contains("--cert")) {
        chosen = -1;
        for (int i = 0; i < list.size(); ++i)
            if (list[i].nickname == args.option("--cert"))
                chosen = i;
        if (chosen < 0)
            return fail(args, QString("No certificate named %1; see yuzupdf certs.").arg(args.option("--cert")));
    }

    Signer::Request request;
    request.input = args.positional[1];
    request.pin = stdinLines().value(0);
    request.documentPassword = documentPassword(args, 1);
    request.nickname = list[chosen].nickname;
    request.reason = args.option("--reason");
    request.location = args.option("--location");
    request.field = args.option("--field");
    const QString look = args.option("--look");
    if (!look.isEmpty() && !QStringList{"standard", "typed", "drawn", "image"}.contains(look))
        return fail(args, QString("--look is typed, drawn, or image."));
    SignatureLooks looks;
    if (!looks.ready(look))
        return fail(args, QString("There's no %1 signature saved yet; set it up in the window under Sign.").arg(look));
    QSizeF box; // the stamp's size in points

    QString error;
    auto doc = PdfOps::load(request.input, request.documentPassword, &error);
    if (!doc)
        return fail(args, error);

    // On a dynamic XFA form, --field names one of the form's own signature
    // fields: by its SOM name, or just its last part (userSig).
    const bool dynamic = !request.field.isEmpty() && Xfa::kind(request.input, request.documentPassword) == Xfa::Kind::Dynamic;
    if (dynamic) {
        const QString wanted = request.field;
        for (const auto &f : XfaEngine::signatureFields(request.input, request.documentPassword)) {
            const QString last = f.name.section('.', -1).section('[', 0, 0);
            if (f.name == wanted || last == wanted) {
                request.xfaField = f.name;
                request.xfaPage = f.page;
                request.xfaRect = f.rect;
                box = f.rect.size();
                break;
            }
        }
        if (request.xfaField.isEmpty())
            return fail(args, QString("This dynamic form has no signature field named %1; see yuzupdf info.").arg(wanted));
        request.field.clear();
    } else if (request.field.isEmpty()) {
        request.page = args.option("--page").isEmpty() ? 0 : args.option("--page").toInt() - 1;
        if (request.page < 0 || request.page >= doc->numPages())
            return fail(args, QString("There is no page %1.").arg(request.page + 1));
        if (!args.has("--invisible")) {
            const QSizeF size = doc->page(request.page)->pageSizeF();
            QList<double> r;
            for (const QString &n : args.option("--rect").split(',', Qt::SkipEmptyParts))
                r << n.toDouble();
            if (r.size() != 4)
                r = {size.width() - 252, size.height() - 108, 216, 72}; // bottom right, 3in x 1in
            request.rect = QRectF(r[0] / size.width(), r[1] / size.height(), r[2] / size.width(), r[3] / size.height());
            box = QSizeF(r[2], r[3]);
        }
    } else {
        for (const auto &value : PdfOps::fields(doc.get())) {
            const QJsonObject f = value.toObject();
            if (f.value("name").toString() != request.field)
                continue;
            const QSizeF size = doc->page(f.value("page").toInt())->pageSizeF();
            const QJsonObject r = f.value("rect").toObject();
            box = QSizeF(r.value("w").toDouble() * size.width(), r.value("h").toDouble() * size.height());
        }
    }
    doc.reset();
    Signer::stamp(request, list[chosen]);

    QTemporaryDir dir;
    if (!look.isEmpty() && look != "standard" && !box.isEmpty()) {
        SignatureLooks::registerFonts();
        request.imagePath = dir.filePath("look.png");
        if (!looks.cardAppearance(look, box, request.text).save(request.imagePath, "PNG"))
            return fail(args, QString("The signature's look couldn't be prepared."));
    }
    request.output = dir.filePath("signed.pdf");
    auto result = Signer::sign(request);
    if (result.ok)
        result = PdfOps::atomicCopy(request.output, args.positional[2]);
    if (!result.ok)
        return fail(args, result.error);
    return succeed(args, {{"output", QFileInfo(args.positional[2]).absoluteFilePath()},
                          {"certificate", request.nickname}},
                   QString("Signed as %1; wrote %2").arg(list[chosen].commonName, args.positional[2]));
}

int updateCheck(const Args &args)
{
    QList<Updater::Item> items;
    if (!args.has("--libraries-only")) {
        items << Updater::checkSource();
        items << Updater::checkPdfium();
    }
    items << Updater::checkLibraries();

    bool stale = false;
    QJsonArray array;
    QString text;
    QStringList staleNames;
    for (const auto &item : items) {
        stale = stale || item.stale;
        if (item.stale)
            staleNames << item.name;
        array.append(QJsonObject{{"name", item.name}, {"built", item.built}, {"current", item.current},
                                 {"stale", item.stale}, {"note", item.note}});
        text += QString("%1 %2: built %3, now %4. %5\n")
                    .arg(item.stale ? "!" : " ", item.name, item.built, item.current.isEmpty() ? "?" : item.current, item.note);
    }

    // For the daily timer: a desktop notification whose button opens
    // bin/update in a terminal.
    if (args.has("--notify") && stale && !QStandardPaths::findExecutable("notify-send").isEmpty()) {
        QProcess notify;
        notify.start("notify-send", {"--app-name=YuzuPDF", "--icon=yuzupdf", "--action=update=Update now", "--wait",
                                     "YuzuPDF updates are available",
                                     QString("%1. Click Update in YuzuPDF or run bin/update.").arg(staleNames.join(", "))});
        notify.waitForFinished(-1);
        if (QString::fromUtf8(notify.readAllStandardOutput()).trimmed() == "update") {
            Updater updater;
            updater.runUpdate();
        }
    }

    if (args.json)
        out() << QJsonDocument(QJsonObject{{"ok", !stale}, {"stale", stale}, {"items", array}}).toJson();
    else
        out() << text << (stale ? "Updates are available; run bin/update.\n" : "YuzuPDF is up to date.\n");
    out().flush();
    return stale ? 10 : 0;
}

int skill(const Args &args)
{
    if (args.positional.value(1) != "install")
        return fail(args, "usage: yuzupdf skill install");
    QFile source(":/skill/SKILL.md");
    if (!source.open(QIODevice::ReadOnly))
        return fail(args, "the bundled skill is missing");
    const QString dir = QDir::homePath() + "/.claude/skills/yuzupdf";
    QDir().mkpath(dir);
    QSaveFile target(dir + "/SKILL.md");
    if (!target.open(QIODevice::WriteOnly) || target.write(source.readAll()) < 0 || !target.commit())
        return fail(args, "could not write " + dir + "/SKILL.md");
    return succeed(args, {{"path", dir + "/SKILL.md"}}, "Installed " + dir + "/SKILL.md");
}

} // namespace

bool isCommand(const QStringList &args)
{
    return !args.isEmpty() && commands.contains(args.first());
}

int run(const QStringList &raw)
{
    const Args args = parse(raw);
    const QString command = raw.first();
    if (command == "--version") {
        out() << Updater::versionText() << "\n";
        return 0;
    }
    if (command == "help" || command == "--help" || command == "-h") {
        out() << usage();
        return 0;
    }
    if (command == "info") return info(args);
    if (command == "verify") return verify(args);
    if (command == "fill") return fill(args);
    if (command == "pages") return pages(args);
    if (command == "certs") return certs(args);
    if (command == "sign") return sign(args);
    if (command == "skill") return skill(args);
    if (command == "update-check") return updateCheck(args);
    if (command == "new") return newDocument(args);
    if (command == "images") return images(args);
    if (command == "combine") return combineFiles(args);
    if (command == "extract") return extract(args);
    if (command == "split") return splitFile(args);
    if (command == "watermark") return watermark(args);
    if (command == "stamp") return stamp(args);
    if (command == "protect") return protect(args);
    if (command == "unprotect") return unprotect(args);
    if (command == "marks") return marksOf(args);
    if (command == "unmark") return unmark(args);
    if (command == "compress") return compress(args);
    if (command == "flatten") return flatten(args);
    if (command == "ocr") return ocr(args);
    if (command == "props") return props(args);
    if (command == "text") return text(args);
    if (command == "unsign") return unsign(args);
    return fail(args, "unknown command " + command);
}

} // namespace Cli
