#include "pdftools.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QHash>
#include <QtMath>
#include <QImageReader>
#include <QLocale>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <algorithm>
#include <poppler-qt6.h>

#include "xfaengine.h"

namespace PdfTools {

namespace {

struct Run {
    bool started = false;
    bool ok = false;
    QByteArray out, err;
};

Run run(const QString &program, const QStringList &args, int timeoutMs, const QByteArray &input = {})
{
    Run result;
    const QString path = QStandardPaths::findExecutable(program);
    if (path.isEmpty())
        return result;
    QProcess process;
    process.start(path, args);
    if (!process.waitForStarted(5000))
        return result;
    result.started = true;
    if (!input.isEmpty())
        process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished(2000);
    }
    result.out = process.readAllStandardOutput();
    result.err = process.readAllStandardError();
    result.ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    return result;
}

QString oneBased(const QList<int> &pages)
{
    QStringList parts;
    for (int p : pages)
        parts << QString::number(p + 1);
    return parts.join(',');
}

QPageLayout layoutFor(const QSizeF &points)
{
    // Exact sizes, no margins: the painter's (0,0) is the page's top left
    // corner and its units are points.
    return QPageLayout(QPageSize(points, QPageSize::Point, QString(), QPageSize::ExactMatch), QPageLayout::Portrait,
                       QMarginsF(0, 0, 0, 0));
}

// Writes a PDF with one page per size, letting `draw` paint each.
Result writePages(const QString &out, const QList<QSizeF> &sizes,
                  const std::function<void(QPainter &, const QSizeF &, int)> &draw)
{
    if (sizes.isEmpty())
        return Result::failure(QObject::tr("A PDF needs at least one page."));
    QPdfWriter writer(out);
    writer.setCreator("YuzuPDF");
    writer.setResolution(72);
    writer.setPageLayout(layoutFor(sizes.first()));
    QPainter painter;
    if (!painter.begin(&writer))
        return Result::failure(QObject::tr("%1 can't be written.").arg(out));
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int i = 0; i < sizes.size(); ++i) {
        if (i > 0) {
            writer.setPageLayout(layoutFor(sizes[i]));
            writer.newPage();
        }
        if (draw) {
            painter.save();
            draw(painter, sizes[i], i);
            painter.restore();
        }
    }
    if (!painter.end())
        return Result::failure(QObject::tr("%1 can't be written.").arg(out));
    return {};
}

// Paints onto the given pages (every page when empty): the marks are drawn
// into a PDF of the same page sizes, which qpdf lays over (or under) the
// document's own pages, upright however each page is rotated.
Result stampPages(const QString &in, const QString &out, const QByteArray &password, QList<int> pages, bool behind,
                  const std::function<void(QPainter &, const QSizeF &, int pageIndex, int nth, int count)> &draw)
{
    QString error;
    auto doc = PdfOps::load(in, password, &error);
    if (!doc)
        return Result::failure(error);
    const int count = doc->numPages();
    if (pages.isEmpty())
        for (int i = 0; i < count; ++i)
            pages << i;
    QList<QSizeF> sizes;
    for (int p : pages) {
        if (p < 0 || p >= count)
            return Result::failure(QObject::tr("There is no page %1.").arg(p + 1));
        auto page = doc->page(p);
        sizes << (page ? page->pageSizeF() : QSizeF(612, 792));
    }
    doc.reset();
    QTemporaryDir dir;
    if (!dir.isValid())
        return Result::failure(QObject::tr("A working folder could not be made."));
    const QString layer = dir.filePath("layer.pdf");
    auto result = writePages(layer, sizes, [&](QPainter &painter, const QSizeF &size, int nth) {
        draw(painter, size, pages[nth], nth, int(pages.size()));
    });
    if (!result.ok)
        return result;
    return PdfOps::runQpdf({in, behind ? "--underlay" : "--overlay", layer, "--to=" + oneBased(pages), "--", out},
                           password);
}

QFont markFont(double size, bool bold = false)
{
    QFont font("Helvetica");
    font.setStyleHint(QFont::SansSerif);
    font.setPointSizeF(std::max(1.0, size));
    font.setBold(bold);
    return font;
}

bool unlockedOrFail(const QString &path, Result *result)
{
    QString error;
    bool locked = false;
    if (PdfOps::load(path, {}, &error, &locked))
        return true;
    *result = Result::failure(locked ? QObject::tr("%1 is password protected; remove its password first.")
                                           .arg(QFileInfo(path).fileName())
                                     : error);
    return false;
}

} // namespace

// ── Paper ───────────────────────────────────────────────────────────────

QStringList paperNames()
{
    return {"letter", "legal", "tabloid", "executive", "a3", "a4", "a5"};
}

QSizeF paperSize(const QString &name, bool landscape)
{
    static const QHash<QString, QSizeF> sizes{{"letter", {612, 792}},  {"legal", {612, 1008}},
                                              {"tabloid", {792, 1224}}, {"executive", {522, 756}},
                                              {"a3", {842, 1191}},      {"a4", {595, 842}},
                                              {"a5", {420, 595}}};
    const QSizeF size = sizes.value(name.toLower(), QSizeF());
    return landscape ? size.transposed() : size;
}

QString defaultPaper()
{
    return QLocale().measurementSystem() == QLocale::ImperialUSSystem ? "letter" : "a4";
}

// ── New documents ───────────────────────────────────────────────────────

Result createBlank(const QString &out, const QSizeF &points, int pages)
{
    if (points.width() < 72 || points.height() < 72 || points.width() > 14400 || points.height() > 14400)
        return Result::failure(QObject::tr("Pages must be between 1 and 200 inches on a side."));
    if (pages < 1 || pages > 2000)
        return Result::failure(QObject::tr("A new PDF can have 1 to 2000 pages."));
    return writePages(out, QList<QSizeF>(pages, points), {});
}

Result createFromImages(const QString &out, const QStringList &images, const QString &paper)
{
    if (images.isEmpty())
        return Result::failure(QObject::tr("Choose at least one picture."));
    QList<QImage> pictures;
    QList<QSizeF> sizes;
    const bool fit = paper.isEmpty() || paper == "fit";
    const QSizeF sheet = fit ? QSizeF() : paperSize(paper);
    if (!fit && sheet.isEmpty())
        return Result::failure(QObject::tr("%1 isn't a paper size.").arg(paper));
    for (const QString &path : images) {
        QImageReader reader(path);
        reader.setAutoTransform(true); // a phone photo's EXIF rotation
        QImage image = reader.read();
        if (image.isNull())
            return Result::failure(QObject::tr("%1 isn't a picture YuzuPDF can read.").arg(QFileInfo(path).fileName()));
        if (fit) {
            double dpi = image.dotsPerMeterX() * 0.0254;
            if (dpi < 96)
                dpi = 150;
            sizes << QSizeF(image.width() * 72.0 / dpi, image.height() * 72.0 / dpi);
        } else {
            sizes << (image.width() > image.height() ? sheet.transposed() : sheet);
        }
        pictures << image;
    }
    return writePages(out, sizes, [&](QPainter &painter, const QSizeF &size, int i) {
        const QImage &image = pictures[i];
        const double margin = fit ? 0 : 36;
        const QRectF area(margin, margin, size.width() - 2 * margin, size.height() - 2 * margin);
        QSizeF drawn = QSizeF(image.size()).scaled(area.size(), Qt::KeepAspectRatio);
        const QRectF target(area.x() + (area.width() - drawn.width()) / 2, area.y() + (area.height() - drawn.height()) / 2,
                            drawn.width(), drawn.height());
        painter.drawImage(target, image);
    });
}

Result combine(const QString &out, const QStringList &pdfs)
{
    if (pdfs.size() < 2)
        return Result::failure(QObject::tr("Choose two or more PDFs to combine."));
    Result failure;
    for (const QString &pdf : pdfs)
        if (!unlockedOrFail(pdf, &failure))
            return failure;
    // The first file leads, so its outline, properties, and form come along.
    QStringList args{QFileInfo(pdfs.first()).absoluteFilePath(), "--pages", ".", "1-z"};
    for (const QString &pdf : pdfs.mid(1))
        args << QFileInfo(pdf).absoluteFilePath() << "1-z";
    args << "--" << out;
    return PdfOps::runQpdf(args, {});
}

// ── Pages ───────────────────────────────────────────────────────────────

QList<int> parsePages(const QString &spec, int count, QString *error)
{
    QList<int> pages;
    const QString trimmed = spec.trimmed().toLower();
    if (trimmed.isEmpty() || trimmed == "all") {
        for (int i = 0; i < count; ++i)
            pages << i;
        return pages;
    }
    auto number = [count](const QString &text, bool *ok) {
        const QString t = text.trimmed();
        if (t == "z") {
            *ok = true;
            return count;
        }
        return t.toInt(ok);
    };
    for (const QString &part : trimmed.split(',', Qt::SkipEmptyParts)) {
        bool okA = false, okB = false;
        int a = 0, b = 0;
        if (part.contains('-')) {
            a = number(part.section('-', 0, 0), &okA);
            b = number(part.section('-', 1), &okB);
        } else {
            a = b = number(part, &okA);
            okB = okA;
        }
        if (!okA || !okB || a < 1 || b < 1 || a > count || b > count) {
            if (error)
                *error = QObject::tr("\"%1\" isn't a page range of this %n-page document.", nullptr, count).arg(part.trimmed());
            return {};
        }
        for (int p = a; a <= b ? p <= b : p >= b; p += a <= b ? 1 : -1)
            pages << p - 1;
    }
    if (pages.isEmpty() && error)
        *error = QObject::tr("Give the pages, like 1-3, 5.");
    return pages;
}

Result insertBlankPage(const QString &in, const QString &out, int afterPage, const QSizeF &points,
                       const QByteArray &password)
{
    QTemporaryDir dir;
    const QString blank = dir.filePath("blank.pdf");
    auto result = createBlank(blank, points.isEmpty() ? paperSize(defaultPaper()) : points, 1);
    if (!result.ok)
        return result;
    return PdfOps::insertPdf(in, out, blank, afterPage, password);
}

Result duplicatePage(const QString &in, const QString &out, int page, const QByteArray &password)
{
    const int count = PdfOps::pageCount(in, password);
    if (page < 0 || page >= count)
        return Result::failure(QObject::tr("There is no page %1.").arg(page + 1));
    QList<int> order;
    for (int i = 0; i < count; ++i) {
        order << i;
        if (i == page)
            order << i;
    }
    return PdfOps::runQpdf({in, "--pages", ".", oneBased(order), "--", out}, password);
}

Result extractPages(const QString &in, const QString &out, const QList<int> &pages, const QByteArray &password)
{
    const int count = PdfOps::pageCount(in, password);
    if (count < 0)
        return Result::failure(QObject::tr("The document could not be read."));
    if (pages.isEmpty())
        return Result::failure(QObject::tr("Choose the pages to extract."));
    for (int p : pages)
        if (p < 0 || p >= count)
            return Result::failure(QObject::tr("There is no page %1.").arg(p + 1));
    return PdfOps::runQpdf({in, "--decrypt", "--pages", ".", oneBased(pages), "--", out}, password);
}

Result split(const QString &in, const QString &folder, const QString &base, int every, const QByteArray &password,
             QStringList *written)
{
    const int count = PdfOps::pageCount(in, password);
    if (count < 0)
        return Result::failure(QObject::tr("The document could not be read."));
    if (every < 1)
        return Result::failure(QObject::tr("Split every 1 or more pages."));
    if (!QFileInfo(folder).isDir())
        return Result::failure(QObject::tr("%1 isn't a folder.").arg(folder));
    QTemporaryDir dir;
    QStringList made;
    for (int start = 0, part = 1; start < count; start += every, ++part) {
        QList<int> pages;
        for (int p = start; p < std::min(count, start + every); ++p)
            pages << p;
        const QString temp = dir.filePath(QString("part%1.pdf").arg(part));
        auto result = extractPages(in, temp, pages, password);
        if (result.ok)
            result = PdfOps::atomicCopy(temp, QDir(folder).filePath(QString("%1-%2.pdf").arg(base).arg(part)));
        if (!result.ok)
            return result;
        made << QDir(folder).filePath(QString("%1-%2.pdf").arg(base).arg(part));
    }
    if (written)
        *written = made;
    return {};
}

// ── Marks ───────────────────────────────────────────────────────────────

Result watermark(const QString &in, const QString &out, const Watermark &mark, const QByteArray &password)
{
    if (mark.text.trimmed().isEmpty())
        return Result::failure(QObject::tr("Type the watermark's text."));
    return stampPages(in, out, password, mark.pages, mark.behind,
                      [&](QPainter &painter, const QSizeF &size, int, int, int) {
                          QFont font = markFont(100, true);
                          const QStringList lines = mark.text.split('\n');
                          double fontSize = mark.fontSize;
                          if (fontSize <= 0) {
                              // As large as fits: the longest line across 80% of
                              // the page along the chosen angle.
                              QFontMetricsF metrics(font);
                              double widest = 1;
                              for (const QString &line : lines)
                                  widest = std::max(widest, metrics.horizontalAdvance(line));
                              const double radians = qDegreesToRadians(mark.angle);
                              const double c = std::abs(std::cos(radians)), s = std::abs(std::sin(radians));
                              const double room = 0.8 * std::min(c > 0.01 ? size.width() / c : 1e9,
                                                                 s > 0.01 ? size.height() / s : 1e9);
                              const double tall = metrics.height() * lines.size();
                              fontSize = std::min(100 * room / widest, 100 * 0.8 * std::min(size.width(), size.height()) / tall);
                          }
                          font.setPointSizeF(std::clamp(fontSize, 6.0, 400.0));
                          painter.setFont(font);
                          painter.setOpacity(std::clamp(mark.opacity, 0.02, 1.0));
                          painter.setPen(QColor(mark.color));
                          painter.translate(size.width() / 2, size.height() / 2);
                          painter.rotate(-mark.angle);
                          const QFontMetricsF metrics(font);
                          const double h = metrics.height() * lines.size();
                          painter.drawText(QRectF(-size.width() * 2, -h / 2, size.width() * 4, h), Qt::AlignCenter,
                                           mark.text);
                      });
}

QString expandSlot(const QString &slot, const HeaderFooter &spec, int pageIndex, int nth, int count)
{
    if (slot.isEmpty())
        return {};
    QString text = slot;
    const QString bates = spec.batesPrefix +
                          QString("%1").arg(spec.batesStart + nth, std::clamp(spec.batesDigits, 1, 12), 10, QChar('0')) +
                          spec.batesSuffix;
    text.replace("{page}", QString::number(pageIndex + spec.startNumber));
    text.replace("{pages}", QString::number(count + spec.startNumber - 1));
    text.replace("{date}", QLocale().toString(spec.date, QLocale::ShortFormat));
    text.replace("{file}", spec.fileName);
    text.replace("{bates}", bates);
    return text;
}

Result headerFooter(const QString &in, const QString &out, const HeaderFooter &spec, const QByteArray &password)
{
    const QStringList cells{spec.topLeft, spec.topCenter, spec.topRight, spec.bottomLeft, spec.bottomCenter, spec.bottomRight};
    if (std::all_of(cells.begin(), cells.end(), [](const QString &s) { return s.trimmed().isEmpty(); }))
        return Result::failure(QObject::tr("Type the text of the header or footer."));
    const int total = PdfOps::pageCount(in, password);
    return stampPages(in, out, password, spec.pages, false,
                      [&](QPainter &painter, const QSizeF &size, int pageIndex, int nth, int) {
                          const QFont font = markFont(spec.fontSize);
                          const QFontMetricsF metrics(font);
                          painter.setFont(font);
                          painter.setPen(QColor(spec.color));
                          const double m = std::clamp(spec.margin, 0.0, std::min(size.width(), size.height()) / 3);
                          const double h = metrics.height();
                          const QRectF top(m, m, size.width() - 2 * m, h);
                          const QRectF bottom(m, size.height() - m - h, size.width() - 2 * m, h);
                          const Qt::Alignment columns[] = {Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight};
                          for (int i = 0; i < 6; ++i) {
                              // {pages} counts the whole document, as readers expect
                              // "Page 3 of 10" even when only some pages are marked.
                              const QString text = expandSlot(cells[i], spec, pageIndex, nth, total);
                              if (!text.isEmpty())
                                  painter.drawText(i < 3 ? top : bottom, columns[i % 3] | Qt::AlignVCenter, text);
                          }
                      });
}

// ── Security ────────────────────────────────────────────────────────────

Result protect(const QString &in, const QString &out, const Protection &protection, const QByteArray &password)
{
    const bool restricted = !protection.print || !protection.copy || !protection.edit || !protection.annotate;
    if (protection.openPassword.isEmpty() && !restricted)
        return Result::failure(QObject::tr("Set a password to open the PDF, or restrict what can be done with it."));
    if (protection.openPassword.contains('\n') || protection.permissionsPassword.contains('\n'))
        return Result::failure(QObject::tr("A password can't contain a line break."));
    if (!protection.permissionsPassword.isEmpty() && protection.permissionsPassword == protection.openPassword && restricted)
        return Result::failure(QObject::tr("Use a different password for the permissions; anyone who can open the PDF could lift them otherwise."));

    QByteArray owner = protection.permissionsPassword;
    if (owner.isEmpty()) {
        // Without restrictions, the open password unlocks everything. With
        // them and no permissions password, nobody gets to lift them.
        if (restricted) {
            QByteArray random(24, 0);
            QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(random.data()), random.size() / 4);
            owner = random.toBase64(QByteArray::Base64UrlEncoding);
        } else {
            owner = protection.openPassword;
        }
    }
    const QString modify = protection.edit ? "all" : protection.annotate ? "annotate" : "none";

    // The passwords go to qpdf in an argument file only this user can read,
    // never on its command line, where other users could see them.
    QTemporaryDir dir;
    if (!dir.isValid())
        return Result::failure(QObject::tr("A working folder could not be made."));
    QFile file(dir.filePath("args"));
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner))
        return Result::failure(QObject::tr("A working folder could not be made."));
    const QList<QByteArray> lines{in.toUtf8(),
                                  "--encrypt",
                                  "--user-password=" + protection.openPassword,
                                  "--owner-password=" + owner,
                                  "--bits=256",
                                  QByteArray("--print=") + (protection.print ? "full" : "none"),
                                  QByteArray("--extract=") + (protection.copy ? "y" : "n"),
                                  "--modify=" + modify.toUtf8(),
                                  "--",
                                  out.toUtf8()};
    for (const QByteArray &line : lines)
        file.write(line + "\n");
    file.close();
    auto result = PdfOps::runQpdf({"@" + file.fileName()}, password);
    QFile::remove(file.fileName());
    return result;
}

Result unprotect(const QString &in, const QString &out, const QByteArray &password)
{
    return PdfOps::runQpdf({in, "--decrypt", out}, password);
}

// ── Optimizing ──────────────────────────────────────────────────────────

bool canCompressImages()
{
    return !QStandardPaths::findExecutable("gs").isEmpty();
}

Result compress(const QString &in, const QString &out, const QByteArray &password, bool images)
{
    QTemporaryDir dir;
    if (!dir.isValid())
        return Result::failure(QObject::tr("A working folder could not be made."));
    const QStringList packing{"--object-streams=generate", "--compress-streams=y", "--recompress-flate",
                              "--compression-level=9", "--remove-unreferenced-resources=yes"};
    const QString packed = dir.filePath("packed.pdf");
    auto result = PdfOps::runQpdf(QStringList{in} + packing + QStringList{packed}, password);
    if (!result.ok)
        return result;
    QString best = packed;

    // Ghostscript redraws the whole document, so it's only for documents it
    // can't harm: no password, no form, no signatures.
    if (images && canCompressImages() && password.isEmpty()) {
        QString error;
        auto doc = PdfOps::load(in, {}, &error);
        if (doc && !doc->isEncrypted() && doc->formType() == Poppler::Document::NoForm) {
            doc.reset();
            const QString redrawn = dir.filePath("redrawn.pdf"), repacked = dir.filePath("repacked.pdf");
            const Run gs = run("gs", {"-q", "-dSAFER", "-dBATCH", "-dNOPAUSE", "-sDEVICE=pdfwrite",
                                      "-dPDFSETTINGS=/ebook", "-dCompatibilityLevel=1.7", "-dAutoRotatePages=/None",
                                      "-dDetectDuplicateImages=true", "-sOutputFile=" + redrawn, in},
                               600000);
            if (gs.ok && PdfOps::pageCount(redrawn, {}) == PdfOps::pageCount(in, {}) &&
                PdfOps::runQpdf(QStringList{redrawn} + packing + QStringList{repacked}, {}).ok &&
                QFileInfo(repacked).size() < QFileInfo(best).size())
                best = repacked;
        }
    }
    // Never hand back something bigger than what came in.
    if (QFileInfo(best).size() >= QFileInfo(in).size())
        best = in;
    return PdfOps::atomicCopy(best, out);
}

Result flatten(const QString &in, const QString &out, const QByteArray &password)
{
    // qpdf flattens what has an appearance and makes the form fields'
    // own; PDFium draws the rest first.
    QTemporaryDir dir;
    const QString drawn = dir.filePath("drawn.pdf");
    QString error;
    if (!XfaEngine::generateAppearances(in, drawn, password, &error))
        return Result::failure(error);
    return PdfOps::runQpdf({drawn, "--generate-appearances", "--flatten-annotations=all", out}, password);
}

// ── Text recognition ────────────────────────────────────────────────────

bool canRecognizeText()
{
    return !QStandardPaths::findExecutable("tesseract").isEmpty();
}

QStringList recognitionLanguages()
{
    const Run r = run("tesseract", {"--list-langs"}, 15000);
    QStringList langs;
    for (const QByteArray &line : (r.out + r.err).split('\n')) {
        const QString l = QString::fromUtf8(line).trimmed();
        if (!l.isEmpty() && !l.contains(' ') && !l.contains(':') && l != "osd")
            langs << l;
    }
    langs.sort();
    return langs;
}

Result recognizeText(const QString &in, const QString &out, const QByteArray &password, const QString &language,
                     const std::function<void(int, int)> &progress, int *recognized)
{
    if (!canRecognizeText())
        return Result::failure(QObject::tr("Recognizing text needs Tesseract. Install the tesseract package and a language for it (tesseract-data-eng for English)."),
                               "no-tesseract");
    const QString lang = language.isEmpty() ? "eng" : language;
    if (!recognitionLanguages().contains(lang))
        return Result::failure(QObject::tr("Tesseract has no %1 language installed (the tesseract-data-%1 package).").arg(lang),
                               "no-language");
    QString error;
    auto doc = PdfOps::load(in, password, &error);
    if (!doc)
        return Result::failure(error);
    doc->setRenderHint(Poppler::Document::Antialiasing);
    doc->setRenderHint(Poppler::Document::TextAntialiasing);

    // Only pages without text of their own: a page that has it already is
    // searchable, and a second layer would double every match.
    QList<int> todo;
    for (int i = 0; i < doc->numPages(); ++i) {
        auto page = doc->page(i);
        if (page && page->text(QRectF()).trimmed().isEmpty())
            todo << i;
    }
    if (todo.isEmpty())
        return Result::failure(QObject::tr("Every page already has text."), "has-text");

    QTemporaryDir dir;
    if (!dir.isValid())
        return Result::failure(QObject::tr("A working folder could not be made."));
    const int dpi = 300;
    QStringList parts;
    for (int n = 0; n < todo.size(); ++n) {
        if (progress)
            progress(n, int(todo.size()));
        auto page = doc->page(todo[n]);
        QImage image = page->renderToImage(dpi, dpi);
        if (image.isNull())
            return Result::failure(QObject::tr("Page %1 could not be drawn.").arg(todo[n] + 1));
        image.setDotsPerMeterX(qRound(dpi / 0.0254));
        image.setDotsPerMeterY(qRound(dpi / 0.0254));
        const QString png = dir.filePath(QString("p%1.png").arg(n)), base = dir.filePath(QString("p%1").arg(n));
        if (!image.convertToFormat(QImage::Format_Grayscale8).save(png, "PNG"))
            return Result::failure(QObject::tr("A working file could not be written."));
        const Run t = run("tesseract", {png, base, "-l", lang, "--dpi", QString::number(dpi), "-c", "textonly_pdf=1", "pdf"},
                          300000);
        if (!t.ok || !QFileInfo::exists(base + ".pdf"))
            return Result::failure(QObject::tr("Tesseract couldn't read page %1: %2")
                                       .arg(todo[n] + 1)
                                       .arg(QString::fromUtf8(t.err).trimmed().section('\n', -1)));
        QFile::remove(png);
        parts << base + ".pdf";
    }
    if (progress)
        progress(int(todo.size()), int(todo.size()));
    doc.reset();

    QString layer = parts.first();
    if (parts.size() > 1) {
        layer = dir.filePath("text.pdf");
        QStringList args{"--empty", "--pages"};
        for (const QString &part : parts)
            args << part << "1";
        args << "--" << layer;
        auto joined = PdfOps::runQpdf(args, {});
        if (!joined.ok)
            return joined;
    }
    if (recognized)
        *recognized = int(todo.size());
    // Under the page: the text is invisible, and the page stays on top.
    return PdfOps::runQpdf({in, "--underlay", layer, "--to=" + oneBased(todo), "--", out}, password);
}

// ── Properties ──────────────────────────────────────────────────────────

QJsonObject properties(Poppler::Document *doc, const QString &path)
{
    const auto version = doc->getPdfVersion();
    QSizeF first;
    if (doc->numPages() > 0)
        if (auto page = doc->page(0))
            first = page->pageSizeF();
    auto when = [](const QDateTime &d) { return d.isValid() ? d.toString(Qt::ISODate) : QString(); };
    return {{"title", doc->title()},
            {"author", doc->author()},
            {"subject", doc->subject()},
            {"keywords", doc->keywords()},
            {"creator", doc->creator()},
            {"producer", doc->producer()},
            {"created", when(doc->creationDate())},
            {"modified", when(doc->modificationDate())},
            {"version", QString("%1.%2").arg(version.major).arg(version.minor)},
            {"pages", doc->numPages()},
            {"pageWidth", first.width()},
            {"pageHeight", first.height()},
            {"encrypted", doc->isEncrypted()},
            {"linearized", doc->isLinearized()},
            {"bytes", QFileInfo(path).size()}};
}

Result setProperties(Poppler::Document *doc, const QJsonObject &values)
{
    bool ok = true;
    if (values.contains("title"))
        ok &= doc->setTitle(values["title"].toString());
    if (values.contains("author"))
        ok &= doc->setAuthor(values["author"].toString());
    if (values.contains("subject"))
        ok &= doc->setSubject(values["subject"].toString());
    if (values.contains("keywords"))
        ok &= doc->setKeywords(values["keywords"].toString());
    if (!ok)
        return Result::failure(QObject::tr("The document's properties couldn't be changed."));
    doc->setModificationDate(QDateTime::currentDateTime());
    return {};
}

// ── Exporting and printing ──────────────────────────────────────────────

QString text(Poppler::Document *doc, const QList<int> &pages)
{
    QStringList out;
    for (int i = 0; i < doc->numPages(); ++i) {
        if (!pages.isEmpty() && !pages.contains(i))
            continue;
        auto page = doc->page(i);
        out << (page ? page->text(QRectF()).trimmed() : QString());
    }
    // Pages end with a form feed, as pdftotext writes them.
    return out.join("\n\f") + "\n";
}

Result exportImages(Poppler::Document *doc, const QString &folder, const QString &base, int dpi, const QList<int> &pages,
                    QStringList *written)
{
    if (!QFileInfo(folder).isDir())
        return Result::failure(QObject::tr("%1 isn't a folder.").arg(folder));
    dpi = std::clamp(dpi, 36, 600);
    QStringList made;
    for (int i = 0; i < doc->numPages(); ++i) {
        if (!pages.isEmpty() && !pages.contains(i))
            continue;
        auto page = doc->page(i);
        const QImage image = page ? page->renderToImage(dpi, dpi) : QImage();
        const QString path = QDir(folder).filePath(QString("%1-%2.png").arg(base).arg(i + 1));
        if (image.isNull() || !image.save(path, "PNG"))
            return Result::failure(QObject::tr("%1 couldn't be written.").arg(path));
        made << path;
    }
    if (written)
        *written = made;
    return {};
}

QList<Printer> printers()
{
    QList<Printer> list;
    const Run names = run("lpstat", {"-e"}, 10000);
    const Run fallback = run("lpstat", {"-d"}, 10000);
    // "system default destination: Office"
    const QString preferred = QString::fromUtf8(fallback.out).section(':', 1).trimmed();
    for (const QByteArray &line : names.out.split('\n')) {
        const QString name = QString::fromUtf8(line).trimmed();
        if (!name.isEmpty())
            list << Printer{name, name == preferred};
    }
    return list;
}

Result print(const QString &path, const QString &printer, int copies, const QString &pages, bool twoSided)
{
    if (QStandardPaths::findExecutable("lp").isEmpty())
        return Result::failure(QObject::tr("Printing needs CUPS (the lp command). Install the cups package."));
    QStringList args;
    if (!printer.isEmpty())
        args << "-d" << printer;
    args << "-n" << QString::number(std::clamp(copies, 1, 999));
    if (!pages.trimmed().isEmpty() && pages.trimmed().toLower() != "all")
        args << "-P" << pages.trimmed().remove(' ');
    if (twoSided)
        args << "-o" << "sides=two-sided-long-edge";
    args << "--" << path;
    const Run r = run("lp", args, 60000);
    if (!r.ok)
        return Result::failure(QObject::tr("The printer didn't take it: %1").arg(QString::fromUtf8(r.err).trimmed()));
    return {};
}

} // namespace PdfTools
