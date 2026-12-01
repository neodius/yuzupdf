#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainter>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <poppler-qt6.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include "backend.h"
#include "filepicker.h"
#include "pagerenderer.h"
#include "pdfops.h"
#include "pdftools.h"
#include "annotedit.h"
#include "signaturelooks.h"
#include "signer.h"
#include "signfield.h"
#include "theme.h"
#include "translator.h"
#include "xfa.h"
#include "xfaengine.h"
#include "updater.h"
#include "appsetup.h"
#include <QQmlApplicationEngine>

// Answers every dialog with a preset path, so the backend's open, save, and
// insert paths run without a portal.
class FakePicker : public FilePicker {
public:
    QString next;
    void openPdf(const QString &tag, const QString &) override { emit picked(tag, next); }
    void savePdf(const QString &tag, const QString &, const QString &) override { emit picked(tag, next); }
};

static QJsonObject fieldNamed(Poppler::Document *doc, const QString &name)
{
    for (const auto &v : PdfOps::fields(doc))
        if (v.toObject().value("name").toString() == name)
            return v.toObject();
    return {};
}

static QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

class YuzuPdfTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_nss;
    QTemporaryDir m_data;
    bool m_canSign = false;

    // How much of `rect` (normalized) on the page is inked, 0 to 1.
    static double inkIn(const QString &path, int pageIndex, const QRectF &rect)
    {
        QString error;
        auto doc = PdfOps::load(path, {}, &error);
        if (!doc)
            return 0;
        auto page = doc->page(pageIndex);
        const QImage image = page->renderToImage(72, 72);
        const QRect box(int(rect.x() * image.width()), int(rect.y() * image.height()), int(rect.width() * image.width()),
                        int(rect.height() * image.height()));
        int inked = 0, all = 0;
        for (int y = box.top(); y <= box.bottom(); ++y)
            for (int x = box.left(); x <= box.right(); ++x, ++all)
                if (qGray(image.pixel(x, y)) < 160)
                    ++inked;
        return all ? double(inked) / all : 0;
    }

    static QRectF rectOf(const QJsonObject &field)
    {
        const QJsonObject r = field.value("rect").toObject();
        return QRectF(r["x"].toDouble(), r["y"].toDouble(), r["w"].toDouble(), r["h"].toDouble());
    }

private slots:
    void initTestCase()
    {
        // Signature looks go to a throwaway folder, not the user's.
        qputenv("YUZUPDF_DATA_DIR", m_data.path().toUtf8());
        SignatureLooks::registerFonts();
        // A throwaway NSS database with a self-signed "CAC" certificate
        // stands in for the card; yuzupdf reads YUZUPDF_NSSDB before NSS
        // starts, so this must happen first.
        if (QStandardPaths::findExecutable("certutil").isEmpty())
            return;
        const QString db = m_nss.filePath("db");
        QDir().mkpath(db);
        QFile noise(m_nss.filePath("noise"));
        QVERIFY(noise.open(QIODevice::WriteOnly));
        noise.write(QByteArray(64, 'n') + QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
        noise.close();
        auto run = [](const QStringList &args) {
            QProcess p;
            p.start("certutil", args);
            p.waitForFinished(60000);
            return p.exitCode() == 0;
        };
        QVERIFY(run({"-N", "-d", "sql:" + db, "--empty-password"}));
        QVERIFY(run({"-S", "-d", "sql:" + db, "-n", "TEST TOKEN:Certificate for Digital Signature", "-s",
                     "CN=DOE.JANE.Q.1234567890,OU=Test,O=Example", "-x", "-t", "CT,C,C", "-k", "rsa", "-g", "2048",
                     "-Z", "SHA256", "-v", "12", "--keyUsage", "digitalSignature,nonRepudiation", "-z",
                     noise.fileName()}));
        qputenv("YUZUPDF_NSSDB", db.toUtf8());
        m_canSign = Signer::ensureReady().ok;
    }

    void loadsTheFixture()
    {
        QString error;
        auto doc = PdfOps::load(FIXTURE, {}, &error);
        QVERIFY2(doc, qPrintable(error));
        QCOMPARE(doc->numPages(), 2);
        const auto info = PdfOps::info(doc.get(), FIXTURE);
        QCOMPARE(info["form"].toString(), QString("acroform"));
        QCOMPARE(fieldNamed(doc.get(), "Name")["kind"].toString(), QString("text"));
        QCOMPARE(fieldNamed(doc.get(), "Justification")["multiline"].toBool(), true);
        QCOMPARE(fieldNamed(doc.get(), "Certify")["kind"].toString(), QString("check"));
        QCOMPARE(fieldNamed(doc.get(), "Station")["choices"].toArray().size(), 3);
        QCOMPARE(fieldNamed(doc.get(), "RequesterSignature")["signed"].toBool(), false);
    }

    void reportsMissingAndBrokenFiles()
    {
        QString error;
        QVERIFY(!PdfOps::load("/nonexistent.pdf", {}, &error));
        QVERIFY(error.contains("doesn't exist"));
        QTemporaryDir dir;
        QFile junk(dir.filePath("junk.pdf"));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write("this is not a pdf");
        junk.close();
        QVERIFY(!PdfOps::load(junk.fileName(), {}, &error));
        QVERIFY(error.contains("isn't a PDF"));
    }

    void fillsAndSavesFields()
    {
        QTemporaryDir dir;
        QString error;
        auto doc = PdfOps::load(FIXTURE, {}, &error);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "Name", "Doe, Jane Q").ok);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "Certify", "yes").ok);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "LeaveType", "Sick").ok);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "Station", "Example Air Base").ok);
        QVERIFY(!PdfOps::setFieldValue(doc.get(), "Station", "Nowhere").ok);
        QVERIFY(!PdfOps::setFieldValue(doc.get(), "Missing", "x").ok);
        const QString out = dir.filePath("filled.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), out).ok);

        auto reread = PdfOps::load(out, {}, &error);
        QVERIFY(reread);
        QCOMPARE(fieldNamed(reread.get(), "Name")["value"].toString(), QString("Doe, Jane Q"));
        QCOMPARE(fieldNamed(reread.get(), "Certify")["checked"].toBool(), true);
        QCOMPARE(fieldNamed(reread.get(), "Station")["value"].toString(), QString("Example Air Base"));
        // The original is untouched.
        auto original = PdfOps::load(FIXTURE, {}, &error);
        QCOMPARE(fieldNamed(original.get(), "Name")["value"].toString(), QString());
    }

    void changesPages()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        QTemporaryDir dir;
        QString error;
        const QString rotated = dir.filePath("rotated.pdf"), moved = dir.filePath("moved.pdf"),
                      deleted = dir.filePath("deleted.pdf"), merged = dir.filePath("merged.pdf");
        QVERIFY(PdfOps::rotatePage(FIXTURE, rotated, 0, 90, {}).ok);
        auto doc = PdfOps::load(rotated, {}, &error);
        QCOMPARE(doc->page(0)->orientation(), Poppler::Page::Landscape);
        // Form fields survive qpdf.
        QCOMPARE(fieldNamed(doc.get(), "Name")["kind"].toString(), QString("text"));

        QVERIFY(PdfOps::movePage(FIXTURE, moved, 1, 0, {}).ok);
        doc = PdfOps::load(moved, {}, &error);
        QVERIFY(doc->page(0)->text(QRectF()).contains("PAGE TWO"));

        QVERIFY(PdfOps::deletePages(FIXTURE, deleted, {0}, {}).ok);
        QCOMPARE(PdfOps::load(deleted, {}, &error)->numPages(), 1);
        QVERIFY(!PdfOps::deletePages(deleted, dir.filePath("none.pdf"), {0}, {}).ok);

        QVERIFY(PdfOps::insertPdf(FIXTURE, merged, deleted, 0, {}).ok);
        doc = PdfOps::load(merged, {}, &error);
        QCOMPARE(doc->numPages(), 3);
        QVERIFY(doc->page(1)->text(QRectF()).contains("PAGE TWO"));
    }

    void annotates()
    {
        QString error;
        auto doc = PdfOps::load(FIXTURE, {}, &error);
        // A box over "The quick brown fox..." becomes a text highlight.
        const auto hits = PdfOps::search(doc.get(), "quick brown");
        QCOMPARE(hits.size(), 1);
        const auto r = hits[0].toObject()["rect"].toObject();
        QVERIFY(PdfOps::addHighlight(doc.get(), 0, QRectF(r["x"].toDouble() - 0.01, r["y"].toDouble() - 0.005,
                                                          r["w"].toDouble() + 0.02, r["h"].toDouble() + 0.01),
                                     "#FFE45C").ok);
        // Underline and strikeout mark the same words.
        QVERIFY(PdfOps::addHighlight(doc.get(), 1, QRectF(0.05, 0.05, 0.9, 0.12), "#E5484D", "underline").ok);
        QVERIFY(PdfOps::addHighlight(doc.get(), 1, QRectF(0.05, 0.05, 0.9, 0.12), "#000000", "strikeout").ok);
        // A click on empty paper says there's no text there.
        QVERIFY(!PdfOps::addHighlight(doc.get(), 0, QRectF(0.9, 0.95, 0.001, 0.001), "#FFE45C").ok);
        QVERIFY(PdfOps::addNote(doc.get(), 0, QPointF(0.8, 0.1), "Check the dates", "#FFD60A").ok);
        QVERIFY(PdfOps::addInk(doc.get(), 0, {{QPointF(0.1, 0.9), QPointF(0.2, 0.92)}}, "#1F4FD8").ok);
        QVERIFY(PdfOps::addFreeText(doc.get(), 1, QRectF(0.1, 0.2, 0.4, 0.05), "Typed remark", "#000000").ok);

        QTemporaryDir dir;
        const QString out = dir.filePath("annotated.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), out).ok);
        auto reread = PdfOps::load(out, {}, &error);
        QStringList types;
        for (const auto &a : PdfOps::annotations(reread.get(), 0))
            types << a.toObject()["type"].toString();
        types.sort();
        QCOMPARE(types, QStringList({"highlight", "ink", "text"}));
        QCOMPARE(PdfOps::annotations(reread.get(), 1).size(), 3);

        const int note = PdfOps::annotations(reread.get(), 0)[0].toObject()["index"].toInt();
        QVERIFY(PdfOps::removeAnnotation(reread.get(), 0, note).ok);
        QCOMPARE(PdfOps::annotations(reread.get(), 0).size(), 2);
    }

    void savesAtomically()
    {
        QTemporaryDir dir;
        const QString target = dir.filePath("copy.pdf");
        QVERIFY(PdfOps::atomicCopy(FIXTURE, target).ok);
        QCOMPARE(readAll(target), readAll(FIXTURE));
        QVERIFY(!PdfOps::atomicCopy(FIXTURE, "/nonexistent-dir/copy.pdf").ok);
    }

    void prefersTheSignatureCertificate()
    {
        QList<Signer::Certificate> list(3);
        list[0].purpose = "Certificate for Digital Signature";
        list[0].issuer = "DOD EMAIL CA-81";
        list[0].signing = true;
        list[1].purpose = "Certificate for PIV Authentication";
        list[1].issuer = "DOD ID CA-79";
        list[1].signing = true;
        list[2].purpose = "Certificate for Key Encipherment";
        for (auto &c : list)
            c.validTo = QDateTime::currentDateTime().addYears(1);
        // The ID certificate, as DoD guidance says, not the email one.
        QCOMPARE(Signer::preferredCertificate(list), 1);
        list[1].validTo = QDateTime::currentDateTime().addDays(-1);
        QCOMPARE(Signer::preferredCertificate(list), 0);
    }

    void stampsLikeAcrobat()
    {
        Signer::Certificate c;
        c.commonName = "DOE.JANE.Q.1234567890";
        Signer::Request request;
        request.reason = "I approve this document";
        Signer::stamp(request, c);
        QCOMPARE(request.leftText, QString("DOE.JANE.Q.\n1234567890"));
        QVERIFY(request.text.startsWith("Digitally signed by DOE.JANE.Q.1234567890\nDate: "));
        QVERIFY(request.text.endsWith("Reason: I approve this document"));
    }

    void signsAndVerifies()
    {
        if (!m_canSign)
            QSKIP("certutil (nss) is not available");
        const auto certificates = Signer::certificates();
        QCOMPARE(certificates.size(), 1);
        QCOMPARE(certificates[0].commonName, QString("DOE.JANE.Q.1234567890"));
        QCOMPARE(certificates[0].purpose, QString("Certificate for Digital Signature"));

        QTemporaryDir dir;
        Signer::Request request;
        request.input = FIXTURE;
        request.output = dir.filePath("signed.pdf");
        request.nickname = certificates[0].nickname;
        request.field = "RequesterSignature";
        Signer::stamp(request, certificates[0]);
        auto result = Signer::sign(request);
        QVERIFY2(result.ok, qPrintable(result.error));

        QString error;
        auto doc = PdfOps::load(request.output, {}, &error);
        auto sigs = PdfOps::signatures(doc.get());
        QCOMPARE(sigs.size(), 1);
        QCOMPARE(sigs[0].toObject()["status"].toString(), QString("valid"));
        QCOMPARE(sigs[0].toObject()["signer"].toString(), QString("DOE.JANE.Q.1234567890"));
        QVERIFY(sigs[0].toObject()["coversDocument"].toBool());

        // Signing the same field again is refused.
        Signer::Request again = request;
        again.input = request.output;
        again.output = dir.filePath("again.pdf");
        QVERIFY(!Signer::sign(again).ok);

        // A second, visible signature on page 2, then an edit: both
        // signatures still verify, and the first no longer covers everything.
        Signer::Request second = request;
        second.input = request.output;
        second.output = dir.filePath("two.pdf");
        second.field.clear();
        second.page = 1;
        second.rect = QRectF(0.5, 0.7, 0.35, 0.09);
        result = Signer::sign(second);
        QVERIFY2(result.ok, qPrintable(result.error));

        doc = PdfOps::load(second.output, {}, &error);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "Name", "Changed after signing").ok);
        const QString edited = dir.filePath("edited.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), edited).ok);
        doc = PdfOps::load(edited, {}, &error);
        sigs = PdfOps::signatures(doc.get());
        QCOMPARE(sigs.size(), 2);
        for (const auto &s : sigs)
            QCOMPARE(s.toObject()["status"].toString(), QString("valid"));
        QVERIFY(!sigs[0].toObject()["coversDocument"].toBool());
        // The edit was appended: the signed bytes are a prefix of the result.
        QVERIFY(readAll(edited).startsWith(readAll(second.output)));
    }

    void clearsSignatures()
    {
        if (!m_canSign)
            QSKIP("certutil (nss) is not available");
        const auto certificates = Signer::certificates();
        QTemporaryDir dir;
        Signer::Request first;
        first.input = FIXTURE;
        first.output = dir.filePath("one.pdf");
        first.nickname = certificates[0].nickname;
        first.field = "RequesterSignature";
        Signer::stamp(first, certificates[0]);
        QVERIFY(Signer::sign(first).ok);
        Signer::Request second = first;
        second.input = first.output;
        second.output = dir.filePath("two.pdf");
        second.field.clear();
        second.page = 1;
        second.rect = QRectF(0.5, 0.7, 0.35, 0.09);
        QVERIFY(Signer::sign(second).ok);

        QString error;
        auto doc = PdfOps::load(second.output, {}, &error);
        auto sigs = PdfOps::signatures(doc.get());
        QCOMPARE(sigs.size(), 2);
        const QString later = sigs[1].toObject()["name"].toString();

        // Clearing the later one: the first still verifies, and the clear is
        // appended to the signed bytes.
        const QString clearedLater = dir.filePath("cleared-later.pdf");
        int cleared = 0;
        auto result = clearSignatures(second.output, clearedLater, {}, {later}, false, &cleared);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(cleared, 1);
        QVERIFY(readAll(clearedLater).startsWith(readAll(second.output)));
        doc = PdfOps::load(clearedLater, {}, &error);
        sigs = PdfOps::signatures(doc.get());
        QCOMPARE(sigs.size(), 2);
        for (const auto &s : sigs) {
            const auto o = s.toObject();
            if (o["name"].toString() == later)
                QCOMPARE(o["signed"].toBool(), false);
            else
                QCOMPARE(o["status"].toString(), QString("valid"));
        }
        // The emptied field can be signed again.
        Signer::Request again = first;
        again.input = clearedLater;
        again.output = dir.filePath("resigned.pdf");
        again.field = later;
        QVERIFY2(Signer::sign(again).ok, qPrintable(Signer::sign(again).error));

        // Clearing the earlier one leaves the later one intact.
        const QString clearedFirst = dir.filePath("cleared-first.pdf");
        QVERIFY(clearSignatures(second.output, clearedFirst, {}, {"RequesterSignature"}, false).ok);
        doc = PdfOps::load(clearedFirst, {}, &error);
        for (const auto &s : PdfOps::signatures(doc.get())) {
            const auto o = s.toObject();
            if (o["name"].toString() == "RequesterSignature")
                QCOMPARE(o["signed"].toBool(), false);
            else
                QCOMPARE(o["status"].toString(), QString("valid"));
        }

        // All at once, fields and all.
        const QString none = dir.filePath("none.pdf");
        QVERIFY(clearSignatures(second.output, none, {}, {}, true, &cleared).ok);
        QCOMPARE(cleared, 2);
        doc = PdfOps::load(none, {}, &error);
        QVERIFY(PdfOps::signatures(doc.get()).isEmpty());
        QCOMPARE(fieldNamed(doc.get(), "Name")["kind"].toString(), QString("text"));
        QCOMPARE(clearSignatures(clearedFirst, dir.filePath("x.pdf"), {}, {"RequesterSignature"}, false).code, QString("nothing"));
        QVERIFY(!clearSignatures(second.output, dir.filePath("x.pdf"), {}, {"Nope"}, false).ok);

        // In the window: Clear all, then Back.
        FakePicker picker;
        Backend backend(&picker, new PageRenderer);
        backend.open(second.output);
        QSignalSpy checked(&backend, &Backend::signaturesChanged);
        QVERIFY(checked.wait(10000));
        QVERIFY(backend.hasSignedSignatures());
        backend.clearAllSignatures(false);
        QVERIFY(checked.wait(10000));
        QVERIFY(!backend.hasSignedSignatures());
        QVERIFY(backend.dirty());
        backend.undo();
        QVERIFY(checked.wait(10000));
        QVERIFY(backend.hasSignedSignatures());
    }

    void makesSignatureLooks()
    {
        SignatureLooks looks;
        QVERIFY(looks.ready("standard"));
        QVERIFY(!looks.ready("typed") && !looks.ready("drawn") && !looks.ready("image"));

        looks.setTyped("  Jane Q. Doe ", "Great Vibes", "#000000");
        QVERIFY(looks.ready("typed"));
        const QImage typed = looks.graphic("typed");
        QVERIFY(!typed.isNull());
        QVERIFY(typed.width() > typed.height() * 2);
        // Remembered for the next run, and only the owner can read it.
        QCOMPARE(SignatureLooks().typedName(), QString("Jane Q. Doe"));
        QCOMPARE(SignatureLooks().typedFont(), QString("Great Vibes"));
        QCOMPARE(QFileInfo(SignatureLooks::directory()).permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());

        QVERIFY(!looks.saveDrawing({}, 2.5, "#1F3A93"));
        QVariantList stroke{QPointF(10, 60), QPointF(40, 20), QPointF(80, 70), QPointF(140, 30)};
        QVERIFY(looks.saveDrawing({QVariant(stroke)}, 2.5, "#1F3A93"));
        QVERIFY(looks.ready("drawn"));
        QVERIFY(!looks.graphic("drawn").isNull());

        // A scan: dark ink on white paper. The paper goes, the ink stays,
        // and the picture is cropped to the ink.
        QImage scan(400, 200, QImage::Format_RGB32);
        scan.fill(Qt::white);
        {
            QPainter p(&scan);
            p.setPen(QPen(QColor("#202040"), 6));
            p.drawLine(100, 120, 300, 80);
        }
        const QString scanPath = m_data.filePath("scan.jpg");
        QVERIFY(scan.save(scanPath));
        QVERIFY(looks.importImage(QUrl::fromLocalFile(scanPath).toString(), true));
        const QImage image = looks.graphic("image");
        QVERIFY(image.width() < 260 && image.height() < 70);
        QVERIFY(image.hasAlphaChannel());
        QCOMPARE(qAlpha(image.pixel(0, 0)), 0);
        QVERIFY(!looks.importImage(m_data.filePath("missing.png"), true));

        // A plain look is the signature fitted to the box; a card look
        // carries the details too.
        const QImage plain = looks.plainAppearance("typed", QSizeF(180, 60));
        QCOMPARE(plain.size(), QSize(720, 240));
        QVERIFY(!SignatureLooks::trimmed(plain).isNull());
        QVERIFY(!looks.cardAppearance("drawn", QSizeF(220, 60), "Digitally signed by DOE.JANE\nDate: 2026.11.27").isNull());

        looks.forget("drawn");
        QVERIFY(!looks.ready("drawn"));
        looks.forget("typed");
        QVERIFY(!looks.ready("typed"));
        looks.forget("image");
    }

    void signsWithALook()
    {
        if (!m_canSign)
            QSKIP("certutil (nss) is not available");
        const auto certificates = Signer::certificates();
        SignatureLooks looks;
        looks.setTyped("Jane Q. Doe", "Dancing Script", "#1F3A93");

        QString error;
        auto fixture = PdfOps::load(FIXTURE, {}, &error);
        const QRectF fieldRect = rectOf(fieldNamed(fixture.get(), "RequesterSignature"));
        const QSizeF page = fixture->page(0)->pageSizeF();
        QCOMPARE(inkIn(FIXTURE, 0, fieldRect), 0.0);

        // The form's own empty field, with the typed look beside the details.
        QTemporaryDir dir;
        Signer::Request request;
        request.input = FIXTURE;
        request.output = dir.filePath("field.pdf");
        request.nickname = certificates[0].nickname;
        request.field = "RequesterSignature";
        Signer::stamp(request, certificates[0]);
        request.imagePath = dir.filePath("look.png");
        QVERIFY(looks.cardAppearance("typed", QSizeF(fieldRect.width() * page.width(), fieldRect.height() * page.height()),
                                     request.text).save(request.imagePath));
        auto result = Signer::sign(request);
        QVERIFY2(result.ok, qPrintable(result.error));
        auto doc = PdfOps::load(request.output, {}, &error);
        auto sigs = PdfOps::signatures(doc.get());
        QCOMPARE(sigs.size(), 1);
        QCOMPARE(sigs[0].toObject()["status"].toString(), QString("valid"));
        QVERIFY(inkIn(request.output, 0, fieldRect) > 0.01);

        // A new box on page 2 with the same look.
        Signer::Request box = request;
        box.input = request.output;
        box.output = dir.filePath("box.pdf");
        box.field.clear();
        box.page = 1;
        box.rect = QRectF(0.45, 0.7, 0.4, 0.09);
        result = Signer::sign(box);
        QVERIFY2(result.ok, qPrintable(result.error));
        doc = PdfOps::load(box.output, {}, &error);
        sigs = PdfOps::signatures(doc.get());
        QCOMPARE(sigs.size(), 2);
        for (const auto &s : sigs)
            QCOMPARE(s.toObject()["status"].toString(), QString("valid"));
        QVERIFY(inkIn(box.output, 1, box.rect) > 0.01);
        looks.forget("typed");
    }

    void placesPlainSignatures()
    {
        FakePicker picker;
        auto *renderer = new PageRenderer;
        Backend backend(&picker, renderer);
        backend.open(FIXTURE);
        QVERIFY(backend.loaded());
        QSignalSpy errors(&backend, &Backend::errorOccurred);

        // Nothing to draw yet.
        backend.addPlainSignature({{"look", "drawn"}, {"field", "RequesterSignature"}});
        QCOMPARE(errors.count(), 1);
        QVERIFY(!backend.dirty());

        backend.looks()->setTyped("Jane Q. Doe", "Caveat", "#000000");
        backend.addPlainSignature({{"look", "typed"}, {"field", "RequesterSignature"}});
        backend.addPlainSignature({{"look", "typed"}, {"page", 1}, {"rect", QRectF(0.1, 0.6, 0.3, 0.08)}});
        QCOMPARE(errors.count(), 1);
        QVERIFY(backend.dirty());
        QCOMPARE(backend.annotations(0).size(), 1);
        QCOMPARE(backend.annotations(0)[0].toMap()["type"].toString(), QString("stamp"));
        QCOMPARE(backend.annotations(1).size(), 1);

        // It's on the page, over the field, and the field is still unsigned.
        QString error;
        auto doc = PdfOps::load(backend.currentVersionPath(), {}, &error);
        const QRectF fieldRect = rectOf(fieldNamed(doc.get(), "RequesterSignature"));
        QVERIFY(inkIn(backend.currentVersionPath(), 0, fieldRect) > 0.01);
        QCOMPARE(PdfOps::signatures(doc.get())[0].toObject()["signed"].toBool(), false);

        backend.undo();
        QCOMPARE(backend.annotations(1).size(), 0);
        backend.looks()->forget("typed");
    }

    void backendSignsWithALook()
    {
        if (!m_canSign)
            QSKIP("certutil (nss) is not available");
        FakePicker picker;
        auto *renderer = new PageRenderer;
        Backend backend(&picker, renderer);
        backend.open(FIXTURE);
        QSignalSpy card(&backend, &Backend::cardChanged);
        backend.refreshCard();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.cardChecking() && !backend.certificates().isEmpty(), 20000);

        // Not set up yet: refused before the card is touched.
        QSignalSpy finished(&backend, &Backend::signingFinished);
        backend.sign({{"certificate", 0}, {"pin", ""}, {"look", "drawn"}, {"field", "RequesterSignature"}});
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished[0][0].toBool(), false);

        QVariantList stroke{QPointF(10, 60), QPointF(40, 20), QPointF(80, 70), QPointF(140, 30)};
        QVERIFY(backend.looks()->saveDrawing({QVariant(stroke)}, 2.5, "#1F3A93"));
        backend.sign({{"certificate", 0}, {"pin", ""}, {"look", "drawn"}, {"field", "RequesterSignature"}});
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 30000);
        QVERIFY2(finished[1][0].toBool(), qPrintable(finished[1][1].toString()));

        QString error;
        auto doc = PdfOps::load(backend.currentVersionPath(), {}, &error);
        const auto sigs = PdfOps::signatures(doc.get());
        QCOMPARE(sigs[0].toObject()["status"].toString(), QString("valid"));
        QVERIFY(inkIn(backend.currentVersionPath(), 0, rectOf(fieldNamed(doc.get(), "RequesterSignature"))) > 0.01);
        backend.looks()->forget("drawn");
    }

    void detectsXfaKinds()
    {
        QCOMPARE(Xfa::kind(FIXTURE, {}), Xfa::Kind::None);
        QCOMPARE(Xfa::kind(FIXTURE_DIR "/xfa-static.pdf", {}), Xfa::Kind::Static);
        QCOMPARE(Xfa::kind(FIXTURE_DIR "/xfa-dynamic.pdf", {}), Xfa::Kind::Dynamic);
    }

    void syncsStaticXfaData()
    {
        QTemporaryDir dir;
        QString error;
        auto doc = PdfOps::load(FIXTURE_DIR "/xfa-static.pdf", {}, &error);
        QVERIFY(doc);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "form1[0].page1[0].Name[0]", "Doe, Jane Q").ok);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "form1[0].page1[0].When[0]", "11/27/2026").ok);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "form1[0].page1[0].Agree[0]", "yes").ok);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "form1[0].page1[0].Note[0]", "not bound").ok);
        const QString fields = dir.filePath("fields.pdf"), synced = dir.filePath("synced.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), fields).ok);
        const auto result = Xfa::syncStatic(fields, synced, {});
        QVERIFY2(result.ok, qPrintable(result.error));

        const QString data = QString::fromUtf8(Xfa::datasets(synced, {}));
        QVERIFY2(data.contains("<Name>Doe, Jane Q</Name>"), qPrintable(data));
        // Dates go into XFA data in canonical form, check boxes as their on value.
        QVERIFY2(data.contains("<When>2026-11-27</When>"), qPrintable(data));
        QVERIFY2(data.contains("<Agree>1</Agree>"), qPrintable(data));
        // A field bound to nothing stays out of the data.
        QVERIFY(!data.contains("not bound"));
        // The update is appended: the fields file is a prefix of the result.
        QVERIFY(readAll(synced).startsWith(readAll(fields)));
        // And the AcroForm still has the values.
        auto reread = PdfOps::load(synced, {}, &error);
        QCOMPARE(fieldNamed(reread.get(), "form1[0].page1[0].Name[0]")["value"].toString(), QString("Doe, Jane Q"));
    }

    void leavesNonXfaFilesAlone()
    {
        QTemporaryDir dir;
        QVERIFY(Xfa::syncStatic(FIXTURE, dir.filePath("same.pdf"), {}).ok);
        QCOMPARE(readAll(dir.filePath("same.pdf")), readAll(FIXTURE));
    }

    // PDFium's XFA engine: lay out a dynamic form, type into a field the way
    // the window does (points from the page's top left), and save.
    void fillsDynamicXfaThroughPdfium()
    {
        XfaEngine engine;
        QString error;
        QVERIFY2(engine.open(FIXTURE_DIR "/xfa-dynamic.pdf", {}, &error), qPrintable(error));
        QCOMPARE(engine.pageCount(), 1);
        const QImage page = engine.render(0, 306);
        QCOMPARE(page.width(), 306);
        QVERIFY(page.height() > 390);
        // The template's captions are drawn, so the page isn't blank.
        QVERIFY(page.convertToFormat(QImage::Format_Grayscale8) != QImage(page.size(), QImage::Format_Grayscale8));

        QVERIFY(engine.fieldTypeAt(0, 150, 30) >= 8); // an XFA field
        engine.mouseMove(0, 150, 30, {}); // XFA widgets want the pointer over them first
        engine.mousePress(0, 150, 30, Qt::LeftButton, {});
        engine.mouseRelease(0, 150, 30, Qt::LeftButton, {});
        QVERIFY(engine.hasFocus());
        for (QChar c : QString("Doe, Jane Q"))
            QVERIFY(engine.key(0, 0, QString(c), {}));
        engine.mousePress(0, 300, 600, Qt::LeftButton, {}); // empty paper
        engine.mouseRelease(0, 300, 600, Qt::LeftButton, {});
        QVERIFY(!engine.hasFocus());

        QTemporaryDir dir;
        const QString out = dir.filePath("filled.pdf");
        QVERIFY2(engine.save(out, true, &error), qPrintable(error));
        engine.close();
        const QString data = QString::fromUtf8(Xfa::datasets(out, {}));
        // PDFium's own writer puts a line break before each value...
        QVERIFY2(data.contains("Doe, Jane Q</Name>"), qPrintable(data));
        // ...which finishing the save takes out again, leaving Adobe's layout.
        const QString finished = dir.filePath("finished.pdf");
        QVERIFY(Xfa::finishPdfiumSave(out, finished, {}).ok);
        const QString clean = QString::fromUtf8(Xfa::datasets(finished, {}));
        QVERIFY2(clean.contains("<Name>Doe, Jane Q</Name>") && clean.contains("<Agree>0</Agree>"), qPrintable(clean));
        // Appended, so the original bytes (and any signature over them) stay.
        QVERIFY(readAll(out).startsWith(readAll(FIXTURE_DIR "/xfa-dynamic.pdf")));
    }

    // A dynamic form's signature field: named by its SOM path from the
    // template, found where PDFium laid it out, signed into the AcroForm
    // field Acrobat signs such a field into, and drawn back into its box.
    void signsDynamicXfaSignatureField()
    {
        const QString form = FIXTURE_DIR "/xfa-dynamic.pdf";
        const QString name = "form1[0].page1[0].Approval[0]";
        const auto inTemplate = Xfa::signatureFields(form, {});
        QCOMPARE(inTemplate.size(), 1);
        QCOMPARE(inTemplate[0].name, name);
        QCOMPARE(inTemplate[0].size, QSizeF(300, 48));

        const auto fields = XfaEngine::signatureFields(form, {});
        QCOMPARE(fields.size(), 1);
        QCOMPARE(fields[0].name, name);
        QCOMPARE(fields[0].page, 0);
        // The content area starts 18pt in; the field is 144pt down it, and
        // its caption takes the top 12pt.
        QCOMPARE(inTemplate[0].inset, QMarginsF(0, 12, 0, 0));
        const QRectF want(18, 174, 300, 36);
        QVERIFY2(qAbs(fields[0].rect.left() - want.left()) < 1 && qAbs(fields[0].rect.top() - want.top()) < 1
                     && qAbs(fields[0].rect.width() - want.width()) < 1 && qAbs(fields[0].rect.height() - want.height()) < 1,
                 qPrintable(QString("%1,%2 %3x%4").arg(fields[0].rect.x()).arg(fields[0].rect.y())
                                .arg(fields[0].rect.width()).arg(fields[0].rect.height())));

        if (!m_canSign)
            QSKIP("certutil (nss) is not available");
        const auto certificates = Signer::certificates();
        QTemporaryDir dir;
        Signer::Request request;
        request.input = form;
        request.output = dir.filePath("signed.pdf");
        request.nickname = certificates[0].nickname;
        request.xfaField = name;
        request.xfaPage = fields[0].page;
        request.xfaRect = fields[0].rect;
        Signer::stamp(request, certificates[0]);
        auto result = Signer::sign(request);
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(!QFile::exists(request.output + ".field.pdf"));

        QString error;
        auto doc = PdfOps::load(request.output, {}, &error);
        const auto sigs = PdfOps::signatures(doc.get());
        QCOMPARE(sigs.size(), 1);
        QCOMPARE(sigs[0].toObject()["name"].toString(), name);
        QCOMPARE(sigs[0].toObject()["status"].toString(), QString("valid"));
        QVERIFY(sigs[0].toObject()["coversDocument"].toBool());
        // Still a dynamic form, and appended to the original bytes.
        QCOMPARE(Xfa::kind(request.output, {}), Xfa::Kind::Dynamic);
        QVERIFY(readAll(request.output).startsWith(readAll(form)));

        // The look, drawn by itself: ink on a transparent background.
        const QImage look = Xfa::fieldAppearance(request.output, {}, name, QSize(600, 96));
        QCOMPARE(look.size(), QSize(600, 96));
        int ink = 0, clear = 0;
        for (int y = 0; y < look.height(); ++y)
            for (int x = 0; x < look.width(); ++x) {
                const QRgb p = look.pixel(x, y);
                if (qAlpha(p) > 200 && qGray(p) < 100)
                    ++ink;
                else if (qAlpha(p) == 0)
                    ++clear;
            }
        QVERIFY2(ink > 200 && clear > look.width() * look.height() / 2, qPrintable(QString("%1 %2").arg(ink).arg(clear)));

        // The window draws it in the form's box, and lists it there.
        FakePicker picker;
        Backend backend(&picker, new PageRenderer);
        backend.open(request.output);
        QCOMPARE(backend.xfaKind(), QString("dynamic"));
        QTRY_VERIFY(!backend.signatures().isEmpty() && backend.signatures()[0].toMap().value("signed").toBool());
        const QVariantMap listed = backend.signatures()[0].toMap();
        QCOMPARE(listed.value("name").toString(), name);
        QCOMPARE(listed.value("page").toInt(), 0);
        QVERIFY(qAbs(listed.value("rect").toMap().value("y").toDouble() - 174.0 / 792) < 0.01);
        const QVariantList onPage = backend.fields(0);
        QCOMPARE(onPage.size(), 1);
        QVERIFY(onPage[0].toMap().value("signed").toBool());

        Backend unsignedBackend(&picker, new PageRenderer);
        unsignedBackend.open(form);
        const QRect box(36, 348, 600, 72); // the signature's box at 2 pixels a point
        const QImage before = unsignedBackend.renderXfa(0, 1224).copy(box);
        const QImage after = backend.renderXfa(0, 1224).copy(box);
        QVERIFY(before != after);
    }

    void registersBothPageSources()
    {
        FakePicker picker;
        auto *renderer = new PageRenderer;
        Backend backend(&picker, renderer);
        QQmlApplicationEngine engine;
        registerPageProviders(engine, backend, renderer);
        QVERIFY(engine.imageProvider("page"));
        QVERIFY(engine.imageProvider("xfa")); // dynamic XFA pages
    }

    void backendDrivesDynamicXfa()
    {
        FakePicker picker;
        Backend backend(&picker, new PageRenderer);
        backend.open(FIXTURE_DIR "/xfa-dynamic.pdf");
        QVERIFY(backend.loaded());
        QCOMPARE(backend.xfaKind(), QString("dynamic"));
        QCOMPARE(backend.pageCount(), 1);
        // PDFium draws and handles the fields; only the signature field,
        // which it can't sign, is the window's.
        const QVariantList fields = backend.fields(0);
        QCOMPARE(fields.size(), 1);
        QCOMPARE(fields[0].toMap().value("kind").toString(), QString("signature"));
        QVERIFY(!fields[0].toMap().value("signed").toBool());
        QVERIFY(!backend.renderXfa(0, 200).isNull());

        QSignalSpy refused(&backend, &Backend::errorOccurred);
        backend.deletePage(0);
        QCOMPARE(refused.count(), 1);
        QCOMPARE(backend.pageCount(), 1);

        backend.xfaMouse(0, "move", 150, 30, Qt::NoButton, 0);
        backend.xfaMouse(0, "press", 150, 30, Qt::LeftButton, 0);
        backend.xfaMouse(0, "release", 150, 30, Qt::LeftButton, 0);
        QVERIFY(backend.xfaFocused());
        for (QChar c : QString("Jane"))
            backend.xfaKey(0, 0, QString(c), 0);
        backend.xfaMouse(0, "press", 300, 600, Qt::LeftButton, 0);
        // Leaving the field turns the change into a version.
        QTRY_VERIFY(backend.canUndo());
        QVERIFY(backend.dirty());
        QVERIFY(Xfa::datasets(backend.currentVersionPath(), {}).contains("<Name>Jane</Name>"));

        backend.undo();
        QVERIFY(!backend.canUndo());
        QVERIFY(backend.canRedo());
        // Reopening a version doesn't count as a change.
        backend.xfaKillFocus();
        QVERIFY(backend.canRedo());
        backend.redo();
        QVERIFY(Xfa::datasets(backend.currentVersionPath(), {}).contains("<Name>Jane</Name>"));
    }

    void backendUndoesRedoesAndSaves()
    {
        FakePicker picker;
        auto *renderer = new PageRenderer;
        Backend backend(&picker, renderer);
        backend.open(FIXTURE);
        QVERIFY(backend.loaded());
        QCOMPARE(backend.pageCount(), 2);
        QVERIFY(!backend.dirty());

        const auto nameId = [&] {
            for (const auto &f : backend.fields(0))
                if (f.toMap()["name"] == "Name")
                    return f.toMap()["id"].toInt();
            return -1;
        };
        const auto nameValue = [&] {
            for (const auto &f : backend.fields(0))
                if (f.toMap()["name"] == "Name")
                    return f.toMap()["value"].toString();
            return QString();
        };
        backend.setFieldText(0, nameId(), "Doe, Jane Q");
        QCOMPARE(nameValue(), QString("Doe, Jane Q"));
        QVERIFY(backend.dirty());
        QVERIFY(backend.canUndo());

        backend.undo();
        QCOMPARE(nameValue(), QString());
        QVERIFY(!backend.dirty());
        backend.redo();
        QCOMPARE(nameValue(), QString("Doe, Jane Q"));

        if (!PdfOps::qpdfPath().isEmpty()) {
            backend.deletePage(1);
            QCOMPARE(backend.pageCount(), 1);
            backend.undo();
            QCOMPARE(backend.pageCount(), 2);
        }

        QTemporaryDir dir;
        picker.next = dir.filePath("saved.pdf");
        QSignalSpy saved(&backend, &Backend::saved);
        backend.save();
        QCOMPARE(saved.count(), 1);
        QVERIFY(!backend.dirty());
        QCOMPARE(readAll(picker.next), readAll(backend.currentVersionPath()));
        QVERIFY(readAll(FIXTURE) != readAll(picker.next));
    }

    void backendCreatesAndProtects()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        FakePicker picker;
        Backend backend(&picker, new PageRenderer);
        backend.newBlank("letter", false, 2);
        QVERIFY(backend.loaded());
        QVERIFY(backend.untitled());
        QVERIFY(backend.dirty());
        QCOMPARE(backend.pageCount(), 2);
        QCOMPARE(backend.fileName(), QString("Untitled.pdf"));

        backend.insertBlankPage(1);
        QCOMPARE(backend.pageCount(), 3);
        backend.addHeaderFooter({{"bottomCenter", "Page {page} of {pages}"}});
        QCOMPARE(backend.search("Page 3 of 3").size(), 1);

        // A password, then back and forward across it.
        backend.protect({{"openPassword", "pw"}});
        QVERIFY(backend.encrypted());
        backend.undo();
        QVERIFY(!backend.encrypted());
        backend.redo();
        QVERIFY(backend.encrypted());
        QCOMPARE(backend.pageCount(), 3);
        backend.rotatePage(0, 90); // qpdf still opens it
        QVERIFY(backend.encrypted());

        QTemporaryDir dir;
        picker.next = dir.filePath("made.pdf");
        backend.save();
        QVERIFY(!backend.untitled());
        QCOMPARE(backend.fileName(), QString("made.pdf"));
        QString error;
        bool locked = false;
        QVERIFY(!PdfOps::load(picker.next, {}, &error, &locked) && locked);
        QVERIFY(PdfOps::load(picker.next, "pw", &error));

        backend.unprotect();
        QVERIFY(!backend.encrypted());
        QVERIFY(backend.dirty());
    }

    void backendAsksForPasswords()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        QTemporaryDir dir;
        const QString locked = dir.filePath("locked.pdf");
        QProcess qpdf;
        qpdf.start(PdfOps::qpdfPath(), {"--encrypt", "--user-password=sekrit", "--owner-password=owner", "--bits=256",
                                        "--", FIXTURE, locked});
        QVERIFY(qpdf.waitForFinished());
        QCOMPARE(qpdf.exitCode(), 0);

        FakePicker picker;
        Backend backend(&picker, new PageRenderer);
        QSignalSpy asked(&backend, &Backend::passwordRequested);
        backend.open(locked);
        QCOMPARE(asked.count(), 1);
        QCOMPARE(asked[0][0].toBool(), false);
        backend.unlock("wrong");
        QCOMPARE(asked.count(), 2);
        QCOMPARE(asked[1][0].toBool(), true);
        backend.unlock("sekrit");
        QVERIFY(backend.loaded());
        QVERIFY(backend.encrypted());

        // Page operations keep working on the encrypted copy.
        backend.rotatePage(0, 90);
        QVERIFY(backend.canUndo());
    }

    // ── Creating and the document tools ─────────────────────────────────

    void createsBlankDocuments()
    {
        QTemporaryDir dir;
        QString error;
        const QString out = dir.filePath("blank.pdf");
        QVERIFY(PdfTools::createBlank(out, PdfTools::paperSize("a4", true), 3).ok);
        auto doc = PdfOps::load(out, {}, &error);
        QVERIFY2(doc, qPrintable(error));
        QCOMPARE(doc->numPages(), 3);
        const QSizeF size = doc->page(2)->pageSizeF();
        QVERIFY(std::abs(size.width() - 842) < 1.5 && std::abs(size.height() - 595) < 1.5);
        QVERIFY(!PdfTools::createBlank(out, QSizeF(10, 10), 1).ok);
        QVERIFY(!PdfTools::createBlank(out, PdfTools::paperSize("letter"), 0).ok);
        QVERIFY(PdfTools::paperNames().contains(PdfTools::defaultPaper()));
    }

    void createsFromPicturesAndCombines()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        QTemporaryDir dir;
        QString error;
        QImage wide(600, 300, QImage::Format_RGB32);
        wide.fill(Qt::black);
        wide.setDotsPerMeterX(qRound(300 / 0.0254));
        wide.setDotsPerMeterY(qRound(300 / 0.0254));
        QVERIFY(wide.save(dir.filePath("wide.png")));
        QImage tall(200, 400, QImage::Format_RGB32);
        tall.fill(Qt::black);
        QVERIFY(tall.save(dir.filePath("tall.jpg")));

        const QString fitted = dir.filePath("fitted.pdf"), letter = dir.filePath("letter.pdf");
        QVERIFY(PdfTools::createFromImages(fitted, {dir.filePath("wide.png"), dir.filePath("tall.jpg")}).ok);
        auto doc = PdfOps::load(fitted, {}, &error);
        QCOMPARE(doc->numPages(), 2);
        // 600 px at 300 dpi is two inches.
        QVERIFY(std::abs(doc->page(0)->pageSizeF().width() - 144) < 1.5);
        QVERIFY(inkIn(fitted, 0, QRectF(0.1, 0.1, 0.8, 0.8)) > 0.95);

        QVERIFY(PdfTools::createFromImages(letter, {dir.filePath("wide.png")}, "letter").ok);
        doc = PdfOps::load(letter, {}, &error);
        // A wide picture turns the page.
        QVERIFY(std::abs(doc->page(0)->pageSizeF().width() - 792) < 1.5);
        QVERIFY(!PdfTools::createFromImages(letter, {dir.filePath("missing.png")}).ok);

        const QString combined = dir.filePath("combined.pdf");
        QVERIFY(PdfTools::combine(combined, {FIXTURE, fitted, FIXTURE}).ok);
        doc = PdfOps::load(combined, {}, &error);
        QCOMPARE(doc->numPages(), 6);
        QVERIFY(doc->page(5)->text(QRectF()).contains("PAGE TWO"));
        QVERIFY(!PdfTools::combine(combined, {FIXTURE}).ok);
    }

    void parsesPageRanges()
    {
        QString error;
        QCOMPARE(PdfTools::parsePages("1-3, 5, z", 6, &error), QList<int>({0, 1, 2, 4, 5}));
        QCOMPARE(PdfTools::parsePages("", 3, &error), QList<int>({0, 1, 2}));
        QCOMPARE(PdfTools::parsePages("3-1", 3, &error), QList<int>({2, 1, 0}));
        QVERIFY(PdfTools::parsePages("2-9", 3, &error).isEmpty());
        QVERIFY(error.contains("2-9"));
        QVERIFY(PdfTools::parsePages("x", 3, &error).isEmpty());
    }

    void organizesPages()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        QTemporaryDir dir;
        QString error;
        const QString blank = dir.filePath("blank.pdf"), twice = dir.filePath("twice.pdf"),
                      extracted = dir.filePath("extracted.pdf");
        QVERIFY(PdfTools::insertBlankPage(FIXTURE, blank, 0, QSizeF(612, 792), {}).ok);
        auto doc = PdfOps::load(blank, {}, &error);
        QCOMPARE(doc->numPages(), 3);
        QVERIFY(doc->page(1)->text(QRectF()).trimmed().isEmpty());
        QVERIFY(doc->page(2)->text(QRectF()).contains("PAGE TWO"));

        QVERIFY(PdfTools::duplicatePage(FIXTURE, twice, 1, {}).ok);
        doc = PdfOps::load(twice, {}, &error);
        QCOMPARE(doc->numPages(), 3);
        QVERIFY(doc->page(2)->text(QRectF()).contains("PAGE TWO"));

        QVERIFY(PdfTools::extractPages(FIXTURE, extracted, {1}, {}).ok);
        doc = PdfOps::load(extracted, {}, &error);
        QCOMPARE(doc->numPages(), 1);
        QVERIFY(doc->page(0)->text(QRectF()).contains("PAGE TWO"));

        QDir(dir.path()).mkdir("parts");
        QStringList written;
        QVERIFY(PdfTools::split(twice, dir.filePath("parts"), "form", 2, {}, &written).ok);
        QCOMPARE(written.size(), 2);
        QCOMPARE(PdfOps::pageCount(dir.filePath("parts/form-1.pdf"), {}), 2);
        QCOMPARE(PdfOps::pageCount(dir.filePath("parts/form-2.pdf"), {}), 1);
    }

    void stampsWatermarksAndNumbers()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        QTemporaryDir dir;
        QString error;
        // On a rotated page as well: the marks stay upright.
        const QString rotated = dir.filePath("rotated.pdf");
        QVERIFY(PdfOps::rotatePage(FIXTURE, rotated, 1, 90, {}).ok);

        PdfTools::Watermark mark;
        mark.text = "DRAFT";
        mark.opacity = 1;
        mark.color = "#000000";
        const QString marked = dir.filePath("marked.pdf");
        QVERIFY(PdfTools::watermark(rotated, marked, mark, {}).ok);
        QVERIFY(inkIn(marked, 0, QRectF(0.3, 0.3, 0.4, 0.4)) > inkIn(rotated, 0, QRectF(0.3, 0.3, 0.4, 0.4)) + 0.05);
        auto doc = PdfOps::load(marked, {}, &error);
        QVERIFY(inkIn(marked, 1, QRectF(0.3, 0.3, 0.4, 0.4)) > inkIn(rotated, 1, QRectF(0.3, 0.3, 0.4, 0.4)) + 0.05);
        // Fields stay fillable.
        QCOMPARE(fieldNamed(doc.get(), "Name")["kind"].toString(), QString("text"));

        PdfTools::HeaderFooter numbers;
        numbers.bottomCenter = "Page {page} of {pages}";
        numbers.topRight = "{bates}";
        numbers.batesPrefix = "ABC";
        numbers.batesStart = 41;
        const QString numbered = dir.filePath("numbered.pdf");
        QVERIFY(PdfTools::headerFooter(rotated, numbered, numbers, {}).ok);
        doc = PdfOps::load(numbered, {}, &error);
        QVERIFY(doc->page(0)->text(QRectF()).contains("Page 1 of 2"));
        QVERIFY(doc->page(1)->text(QRectF()).contains("ABC000042"));
        // The footer sits at the bottom of the page as it's shown.
        const auto hits = PdfOps::search(doc.get(), "Page 2 of 2");
        QCOMPARE(hits.size(), 1);
        QVERIFY(hits[0].toObject()["rect"].toObject()["y"].toDouble() > 0.85);
        QCOMPARE(PdfTools::expandSlot("{file} {page}", numbers, 4, 4, 9), QString(" 5"));
        QVERIFY(!PdfTools::headerFooter(rotated, numbered, PdfTools::HeaderFooter(), {}).ok);
    }

    void findsUpdatesAndRemovesMarks()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        QTemporaryDir dir;
        QString error;
        const QString rotated = dir.filePath("rotated.pdf");
        QVERIFY(PdfOps::rotatePage(FIXTURE, rotated, 1, 90, {}).ok);
        QVERIFY(PdfTools::marks(rotated, {}).isEmpty());

        PdfTools::Watermark mark;
        mark.text = "DRAFT";
        mark.opacity = 1;
        mark.color = "#000000";
        PdfTools::HeaderFooter numbers;
        numbers.bottomCenter = "Page {page} of {pages}";
        PdfTools::HeaderFooter bates;
        bates.kind = "bates";
        bates.bottomRight = "{bates}";
        bates.batesPrefix = "ZZ";
        const QString a = dir.filePath("a.pdf"), b = dir.filePath("b.pdf"), c = dir.filePath("c.pdf");
        QVERIFY(PdfTools::watermark(rotated, a, mark, {}).ok);
        QVERIFY(PdfTools::headerFooter(a, b, numbers, {}).ok);
        QVERIFY(PdfTools::headerFooter(b, c, bates, {}).ok);

        auto found = PdfTools::marks(c, {});
        QCOMPARE(found.size(), 3);
        QStringList kinds;
        for (const auto &m : found)
            kinds << m.kind;
        kinds.sort();
        QCOMPARE(kinds, QStringList({"bates", "headerFooter", "watermark"}));
        for (const auto &m : found) {
            QCOMPARE(m.pages, 2);
            if (m.kind == "watermark")
                QCOMPARE(m.settings["text"].toString(), QString("DRAFT"));
            if (m.kind == "headerFooter")
                QCOMPARE(m.settings["bottomCenter"].toString(), QString("Page {page} of {pages}"));
        }

        // Taking the header and footer off leaves the others and the page.
        const QString noNumbers = dir.filePath("no-numbers.pdf");
        int removed = 0;
        QVERIFY(PdfTools::removeMarks(c, noNumbers, {}, "headerFooter", &removed).ok);
        QCOMPARE(removed, 2);
        auto doc = PdfOps::load(noNumbers, {}, &error);
        QVERIFY(PdfOps::search(doc.get(), "Page 1 of 2").isEmpty());
        QCOMPARE(PdfOps::search(doc.get(), "ZZ000001").size(), 1);
        QVERIFY(doc->page(0)->text(QRectF()).contains("REQUEST FOR LEAVE"));
        QCOMPARE(fieldNamed(doc.get(), "Name")["kind"].toString(), QString("text"));
        QCOMPARE(PdfTools::marks(noNumbers, {}).size(), 2);

        // All of them off: the pages look as they did before any mark.
        const QString clean = dir.filePath("clean.pdf");
        QVERIFY(PdfTools::removeMarks(c, clean, {}, {}).ok);
        QVERIFY(PdfTools::marks(clean, {}).isEmpty());
        for (int p = 0; p < 2; ++p)
            QCOMPARE(PdfOps::load(clean, {}, &error)->page(p)->renderToImage(40, 40),
                     PdfOps::load(rotated, {}, &error)->page(p)->renderToImage(40, 40));
        QCOMPARE(PdfTools::removeMarks(clean, dir.filePath("x.pdf"), {}, "watermark").code, QString("nothing"));

        // Behind a page with a solid background, a watermark can't show.
        const QString solid = dir.filePath("solid.pdf");
        QVERIFY(PdfTools::createFromImages(solid, {[&] {
                                                QImage white(300, 300, QImage::Format_RGB32);
                                                white.fill(Qt::white);
                                                white.save(dir.filePath("white.png"));
                                                return dir.filePath("white.png");
                                            }()}, "letter").ok);
        // Pictures sit inside a margin; fill the page edge to edge instead.
        QVERIFY(PdfTools::createFromImages(solid, {dir.filePath("white.png")}, "fit").ok);
        mark.behind = true;
        QCOMPARE(PdfTools::watermark(solid, dir.filePath("hidden.pdf"), mark, {}).code, QString("hidden"));
        mark.behind = false;
        QVERIFY(PdfTools::watermark(solid, dir.filePath("shown.pdf"), mark, {}).ok);
        // Behind on the form, which has no background, shows and is found.
        mark.behind = true;
        QVERIFY(PdfTools::watermark(FIXTURE, dir.filePath("under.pdf"), mark, {}).ok);
        QCOMPARE(PdfTools::marks(dir.filePath("under.pdf"), {}).value(0).kind, QString("watermark"));
        QVERIFY(PdfTools::removeMarks(dir.filePath("under.pdf"), dir.filePath("under-gone.pdf"), {}, "watermark").ok);
        QCOMPARE(PdfOps::load(dir.filePath("under-gone.pdf"), {}, &error)->page(0)->renderToImage(40, 40),
                 PdfOps::load(FIXTURE, {}, &error)->page(0)->renderToImage(40, 40));

        // Password-protected documents too.
        PdfTools::Protection protection;
        protection.openPassword = "pw";
        const QString locked = dir.filePath("locked.pdf"), lockedClean = dir.filePath("locked-clean.pdf");
        QVERIFY(PdfTools::protect(c, locked, protection, {}).ok);
        QCOMPARE(PdfTools::marks(locked, "pw").size(), 3);
        QVERIFY(PdfTools::removeMarks(locked, lockedClean, "pw", "watermark").ok);
        QCOMPARE(PdfTools::marks(lockedClean, "pw").size(), 2);
        bool needs = false;
        QVERIFY(!PdfOps::load(lockedClean, {}, &error, &needs) && needs);
    }

    void backendReplacesAndRemovesMarks()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        FakePicker picker;
        Backend backend(&picker, new PageRenderer);
        backend.open(FIXTURE);
        backend.addHeaderFooter({{"bottomCenter", "Page {page} of {pages}"}});
        QCOMPARE(backend.search("Page 1 of 2").size(), 1);
        QCOMPARE(backend.marks().size(), 1);
        // Applying again replaces the one there instead of stacking.
        backend.addHeaderFooter({{"bottomCenter", "Sheet {page}"}});
        QVERIFY(backend.search("Page 1 of 2").isEmpty());
        QCOMPARE(backend.search("Sheet 1").size(), 1);
        QCOMPARE(backend.marks().size(), 1);
        QCOMPARE(backend.marks()[0].toMap()["settings"].toMap()["bottomCenter"].toString(), QString("Sheet {page}"));
        backend.addWatermark({{"text", "COPY"}});
        QCOMPARE(backend.marks().size(), 2);
        backend.removeMarks("headerFooter");
        QVERIFY(backend.search("Sheet 1").isEmpty());
        QCOMPARE(backend.marks().size(), 1);
        backend.undo();
        QCOMPARE(backend.search("Sheet 1").size(), 1);
    }

    // How much of `rect` on page 0 of a file is inked, at 72 dpi.
    static double inkAt(const QString &path, const QRectF &rect, int page = 0) { return inkIn(path, page, rect); }

    void movesResizesAndRotatesAnnotations()
    {
        QTemporaryDir dir;
        QString error;
        auto doc = PdfOps::load(FIXTURE, {}, &error);
        // A text box, a drawing, a rectangle, an arrow, and a picture, all
        // in the empty lower part of page 1.
        QVERIFY(PdfOps::addFreeText(doc.get(), 0, QRectF(0.1, 0.7, 0.3, 0.04), "Moved words here", "#000000", 14).ok);
        QVERIFY(PdfOps::addInk(doc.get(), 0, {{QPointF(0.1, 0.8), QPointF(0.2, 0.85), QPointF(0.3, 0.8)}}, "#000000", 3).ok);
        QVERIFY(PdfOps::addShape(doc.get(), 0, "rectangle", QPointF(0.5, 0.7), QPointF(0.7, 0.78), "#000000", 3).ok);
        QVERIFY(PdfOps::addShape(doc.get(), 0, "arrow", QPointF(0.5, 0.85), QPointF(0.7, 0.9), "#000000", 3).ok);
        QImage picture(200, 100, QImage::Format_ARGB32);
        picture.fill(Qt::black);
        QVERIFY(PdfOps::addImageStamp(doc.get(), 0, QRectF(0.75, 0.7, 0.2, 0.05), picture).ok);
        const QString placed = dir.filePath("placed.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), placed).ok);

        doc = PdfOps::load(placed, {}, &error);
        QHash<QString, int> indexOf;
        for (const auto &v : PdfOps::annotations(doc.get(), 0)) {
            const auto a = v.toObject();
            QVERIFY2(!a["name"].toString().isEmpty() || a["type"].toString() == "unknown", "new annotations are named");
            indexOf[a["type"].toString() + (a["type"].toString() == "line" && indexOf.contains("line") ? "2" : "")] = a["index"].toInt();
        }
        // Move every one of them up into the blank band at 0.6, turned 30
        // degrees, one version after another.
        QString current = placed;
        const QStringList kinds{"text", "ink", "shape", "line", "stamp"};
        for (int k = 0; k < kinds.size(); ++k) {
            doc = PdfOps::load(current, {}, &error);
            const int index = indexOf.value(kinds[k]);
            QJsonObject a;
            for (const auto &v : PdfOps::annotations(doc.get(), 0))
                if (v.toObject()["index"].toInt() == index)
                    a = v.toObject();
            QCOMPARE(a["type"].toString(), kinds[k]);
            const QJsonObject r = a["rect"].toObject();
            const QRectF from(r["x"].toDouble(), r["y"].toDouble(), r["w"].toDouble(), r["h"].toDouble());
            const QRectF to(0.05 + 0.19 * k, 0.6, from.width() * 0.8, from.height() * 1.2);
            QString name;
            QVERIFY(PdfOps::prepareReshape(doc.get(), 0, index, from, to, &name).ok);
            QVERIFY(!name.isEmpty());
            const QString staged = dir.filePath(QString("staged%1.pdf").arg(k)), next = dir.filePath(QString("v%1.pdf").arg(k));
            QVERIFY(PdfOps::saveWithChanges(doc.get(), staged).ok);
            const auto result = AnnotEdit::place(staged, next, {}, 0, name, to, 30);
            QVERIFY2(result.ok, qPrintable(kinds[k] + ": " + result.error));
            const auto extras = AnnotEdit::extras(next, {}, 0);
            QVERIFY(extras.contains(name));
            QCOMPARE(qRound(extras[name].rotation), 30);
            QVERIFY(std::abs(extras[name].box.x() - to.x()) < 0.002 && std::abs(extras[name].box.width() - to.width()) < 0.002);
            // It's drawn where it went, and gone from where it was.
            QVERIFY2(inkAt(next, extras[name].box.adjusted(-0.03, -0.03, 0.03, 0.03)) > 0.002, qPrintable(kinds[k]));
            current = next;
        }
        doc = PdfOps::load(current, {}, &error);
        // Nothing is left in the lower band where they started, but the
        // line printed across the page there.
        QVERIFY(inkAt(current, QRectF(0.08, 0.69, 0.25, 0.06)) < 0.002);
        QVERIFY(inkAt(current, QRectF(0.72, 0.72, 0.25, 0.06)) < 0.002);
        // The text box kept its words, re-laid at the new size, not
        // stretched; the boundary holds the turned box.
        const auto byIndex = [&](int index) {
            for (const auto &v : PdfOps::annotations(doc.get(), 0))
                if (v.toObject()["index"].toInt() == index)
                    return v.toObject();
            return QJsonObject();
        };
        const auto text = byIndex(indexOf["text"]);
        QCOMPARE(text["contents"].toString(), QString("Moved words here"));
        QVERIFY(text["rect"].toObject()["h"].toDouble() > 0.06);

        // Turning back to 0 and moving again starts from the placed box.
        const auto extras = AnnotEdit::extras(current, {}, 0);
        const QString stampName = byIndex(indexOf["stamp"])["name"].toString();
        const QRectF stampBox = extras[stampName].box;
        const QString back = dir.filePath("back.pdf");
        QVERIFY(AnnotEdit::place(current, back, {}, 0, stampName, stampBox.translated(0, 0.1), 0).ok);
        const auto again = AnnotEdit::extras(back, {}, 0);
        QCOMPARE(again[stampName].rotation, 0.0);
        QVERIFY(inkAt(back, again[stampName].box.adjusted(0.01, 0.01, -0.01, -0.01)) > 0.9); // the black picture, whole

        // Highlights stay with their text.
        doc = PdfOps::load(FIXTURE, {}, &error);
        QVERIFY(PdfOps::addHighlight(doc.get(), 1, QRectF(0.05, 0.05, 0.9, 0.12), "#FFE45C").ok);
        QString name;
        QVERIFY(!PdfOps::prepareReshape(doc.get(), 1, 0, QRectF(0, 0, 1, 1), QRectF(0, 0, 1, 1), &name).ok);
        QVERIFY(!AnnotEdit::place(placed, dir.filePath("x.pdf"), {}, 0, "no-such-name", QRectF(0.1, 0.1, 0.1, 0.1), 0).ok);
    }

    // A text box saved by an earlier YuzuPDF (no name, Poppler's own font)
    // and opened again: moving it named it through poppler-qt, and saving
    // that made Poppler 26.10 crash subsetting the box's font.
    void movesTextBoxFromEarlierSave()
    {
        QTemporaryDir dir;
        QString error;
        auto doc = PdfOps::load(FIXTURE, {}, &error);
        {
            auto page = doc->page(0);
            auto box = std::make_unique<Poppler::TextAnnotation>(Poppler::TextAnnotation::InPlace);
            box->setBoundary(QRectF(0.1, 0.7, 0.3, 0.04));
            box->setContents("11/29/2026");
            box->setTextFont(QFont("Helvetica", 12));
            box->setTextColor(Qt::black);
            page->addAnnotation(box.get());
        }
        const QString earlier = dir.filePath("earlier.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), earlier).ok);
        doc.reset();

#ifdef __GLIBC__
        // The crash read memory already freed, so it only came some of the
        // time; scribbling over freed memory makes it come every time.
        mallopt(M_PERTURB, 0xa5);
        const auto unperturb = qScopeGuard([] { mallopt(M_PERTURB, 0); });
#endif
        FakePicker picker;
        Backend backend(&picker, new PageRenderer);
        backend.open(earlier);
        QVariantMap box = backend.annotations(0).last().toMap();
        QVERIFY(box["textBox"].toBool());
        QVERIFY(box["name"].toString().isEmpty());
        QSignalSpy errors(&backend, &Backend::errorOccurred);
        const QRectF to(0.1, 0.6, 0.3, 0.04);
        backend.transformAnnotation(0, box["index"].toInt(), to, 30);
        QCOMPARE(errors.count(), 0);
        box = backend.annotations(0).last().toMap();
        QVERIFY(!box["name"].toString().isEmpty());
        QCOMPARE(box["contents"].toString(), QString("11/29/2026"));
        QCOMPARE(qRound(box["rotation"].toDouble()), 30);
        QVERIFY(std::abs(box["box"].toMap()["y"].toDouble() - to.y()) < 0.002);
        const QString moved = backend.currentVersionPath();
        QVERIFY(inkAt(moved, to.adjusted(-0.03, -0.03, 0.03, 0.03)) > 0.002);
        QVERIFY(inkAt(moved, QRectF(0.1, 0.7, 0.3, 0.04)) < 0.002);

        // Named now, so moving it again finds it by that name.
        const QString name = box["name"].toString();
        backend.transformAnnotation(0, box["index"].toInt(), to.translated(0, -0.1), 0);
        QCOMPARE(errors.count(), 0);
        box = backend.annotations(0).last().toMap();
        QCOMPARE(box["name"].toString(), name);
        QCOMPARE(qRound(box["rotation"].toDouble()), 0);

        // The saved copy carries it too.
        const QString out = dir.filePath("out.pdf");
        picker.next = out;
        backend.saveAs();
        doc = PdfOps::load(out, {}, &error);
        QVERIFY(doc);
        bool kept = false;
        for (const auto &v : PdfOps::annotations(doc.get(), 0))
            kept |= v.toObject()["name"].toString() == name && v.toObject()["contents"].toString() == "11/29/2026";
        QVERIFY(kept);
    }

    void backendMovesObjects()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        FakePicker picker;
        Backend backend(&picker, new PageRenderer);
        backend.open(FIXTURE);
        backend.addFreeText(0, QRectF(0.1, 0.7, 0.3, 0.04), "Box", "#000000", 12);
        QVariantMap box = backend.annotations(0).last().toMap();
        QCOMPARE(box["type"].toString(), QString("text"));
        QVERIFY(box["movable"].toBool() && box["rotatable"].toBool());
        backend.transformAnnotation(0, box["index"].toInt(), QRectF(0.2, 0.6, 0.3, 0.04), 90);
        box = backend.annotations(0).last().toMap();
        QCOMPARE(qRound(box["rotation"].toDouble()), 90);
        QVERIFY(std::abs(box["box"].toMap()["x"].toDouble() - 0.2) < 0.002);
        backend.undo();
        QCOMPARE(qRound(backend.annotations(0).last().toMap()["rotation"].toDouble()), 0);

        // The watermark: moved, made bigger, and turned, on every page.
        backend.addWatermark({{"text", "MOVE ME"}, {"angle", 0}, {"opacity", 1}, {"color", "#000000"}});
        QVariantMap frame = backend.watermarkFrame(0);
        QVERIFY(!frame.isEmpty());
        QCOMPARE(qRound(frame["rotation"].toDouble()), 0);
        const double w = frame["w"].toDouble();
        backend.transformWatermark(0, QRectF(0.1, 0.1, w * 0.5, frame["h"].toDouble() * 0.5), 30);
        frame = backend.watermarkFrame(1);
        QCOMPARE(qRound(frame["rotation"].toDouble()), 30);
        QVERIFY(std::abs(frame["w"].toDouble() - w * 0.5) < 0.01);
        QVERIFY(std::abs(frame["x"].toDouble() - 0.1) < 0.01);
        QCOMPARE(backend.marks().size(), 1);
        // It's drawn there, not in the middle any more.
        QVERIFY(inkIn(backend.currentVersionPath(), 1, QRectF(0.08, 0.05, w * 0.6, 0.2)) > 0.01);
    }

    void protectsAndUnprotects()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        QTemporaryDir dir;
        QString error;
        bool locked = false;
        PdfTools::Protection protection;
        protection.openPassword = "open sesame";
        protection.print = false;
        const QString out = dir.filePath("locked.pdf"), opened = dir.filePath("opened.pdf");
        QVERIFY(PdfTools::protect(FIXTURE, out, protection, {}).ok);
        QVERIFY(!PdfOps::load(out, {}, &error, &locked));
        QVERIFY(locked);
        auto doc = PdfOps::load(out, "open sesame", &error);
        QVERIFY2(doc, qPrintable(error));
        QVERIFY(!doc->okToPrint());
        QVERIFY(doc->okToCopy());
        QVERIFY(!readAll(out).contains("open sesame"));

        QVERIFY(PdfTools::unprotect(out, opened, "open sesame").ok);
        doc = PdfOps::load(opened, {}, &error);
        QVERIFY(doc && !doc->isEncrypted());
        QVERIFY(!PdfTools::protect(FIXTURE, out, PdfTools::Protection(), {}).ok);
    }

    void compressesAndFlattens()
    {
        if (PdfOps::qpdfPath().isEmpty())
            QSKIP("qpdf is not installed");
        QTemporaryDir dir;
        QString error;
        const QString small = dir.filePath("small.pdf"), flat = dir.filePath("flat.pdf");
        QVERIFY(PdfTools::compress(FIXTURE, small, {}, true).ok);
        QVERIFY(QFileInfo(small).size() <= QFileInfo(FIXTURE).size());
        QCOMPARE(PdfOps::pageCount(small, {}), 2);

        auto doc = PdfOps::load(FIXTURE, {}, &error);
        QVERIFY(PdfOps::setFieldValue(doc.get(), "Name", "Flat, Fran").ok);
        QVERIFY(PdfOps::addShape(doc.get(), 0, "rectangle", QPointF(0.1, 0.8), QPointF(0.3, 0.9), "#000000", 3).ok);
        const QString filled = dir.filePath("filled.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), filled).ok);
        QVERIFY(PdfTools::flatten(filled, flat, {}).ok);
        doc = PdfOps::load(flat, {}, &error);
        // Only the empty signature field is left: it has nothing to draw yet,
        // and can still be signed.
        const auto left = PdfOps::fields(doc.get());
        QCOMPARE(left.size(), 1);
        QCOMPARE(left[0].toObject()["kind"].toString(), QString("signature"));
        QVERIFY(PdfOps::annotations(doc.get(), 0).isEmpty());
        QVERIFY(doc->page(0)->text(QRectF()).contains("Flat, Fran"));
        QVERIFY(inkIn(flat, 0, QRectF(0.1, 0.8, 0.2, 0.1)) > 0.01);
    }

    void drawsShapes()
    {
        QString error;
        auto doc = PdfOps::load(FIXTURE, {}, &error);
        QVERIFY(PdfOps::addShape(doc.get(), 0, "ellipse", QPointF(0.5, 0.5), QPointF(0.4, 0.4), "#E5484D").ok);
        QVERIFY(PdfOps::addShape(doc.get(), 0, "arrow", QPointF(0.1, 0.1), QPointF(0.3, 0.2), "#1F4FD8").ok);
        QVERIFY(PdfOps::addShape(doc.get(), 0, "line", QPointF(0.1, 0.3), QPointF(0.3, 0.3), "#1F4FD8").ok);
        QVERIFY(!PdfOps::addShape(doc.get(), 0, "rectangle", QPointF(0.1, 0.1), QPointF(0.1, 0.1), "#000000").ok);
        QVERIFY(!PdfOps::addShape(doc.get(), 0, "star", QPointF(0.1, 0.1), QPointF(0.2, 0.2), "#000000").ok);
        QTemporaryDir dir;
        const QString out = dir.filePath("shapes.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), out).ok);
        auto reread = PdfOps::load(out, {}, &error);
        QStringList types;
        for (const auto &a : PdfOps::annotations(reread.get(), 0))
            types << a.toObject()["type"].toString();
        types.sort();
        QCOMPARE(types, QStringList({"line", "line", "shape"}));
        QVERIFY(inkIn(out, 0, QRectF(0.38, 0.38, 0.24, 0.24)) > 0.005);
    }

    void editsPropertiesAndExports()
    {
        QTemporaryDir dir;
        QString error;
        auto doc = PdfOps::load(FIXTURE, {}, &error);
        QVERIFY(PdfTools::setProperties(doc.get(), {{"title", "Leave Request"}, {"author", "Doe, Jane"},
                                                    {"keywords", "leave, form"}}).ok);
        const QString out = dir.filePath("props.pdf");
        QVERIFY(PdfOps::saveWithChanges(doc.get(), out).ok);
        auto reread = PdfOps::load(out, {}, &error);
        const QJsonObject props = PdfTools::properties(reread.get(), out);
        QCOMPARE(props["title"].toString(), QString("Leave Request"));
        QCOMPARE(props["author"].toString(), QString("Doe, Jane"));
        QCOMPARE(props["keywords"].toString(), QString("leave, form"));
        QCOMPARE(props["pages"].toInt(), 2);

        const QString text = PdfTools::text(reread.get());
        QVERIFY(text.contains("quick brown"));
        QVERIFY(text.contains('\f'));
        QVERIFY(!PdfTools::text(reread.get(), {0}).contains("PAGE TWO"));
        QStringList written;
        QVERIFY(PdfTools::exportImages(reread.get(), dir.path(), "page", 50, {1}, &written).ok);
        QCOMPARE(written, QStringList({dir.filePath("page-2.png")}));
        QVERIFY(!QImage(written.first()).isNull());
    }

    void recognizesText()
    {
        if (PdfOps::qpdfPath().isEmpty() || !PdfTools::canRecognizeText() ||
            !PdfTools::recognitionLanguages().contains("eng"))
            QSKIP("tesseract with English is not installed");
        QTemporaryDir dir;
        QString error;
        // A "scan": a page that is only a picture of words.
        QImage scan(1700, 2200, QImage::Format_RGB32);
        scan.fill(Qt::white);
        {
            QPainter painter(&scan);
            QFont font("Helvetica");
            font.setPixelSize(80);
            painter.setFont(font);
            painter.setPen(Qt::black);
            painter.drawText(QRect(150, 300, 1400, 200), Qt::AlignLeft, "Invoice number 4471");
        }
        scan.setDotsPerMeterX(qRound(200 / 0.0254));
        scan.setDotsPerMeterY(qRound(200 / 0.0254));
        QVERIFY(scan.save(dir.filePath("scan.png")));
        const QString scanned = dir.filePath("scanned.pdf"), mixed = dir.filePath("mixed.pdf"),
                      read = dir.filePath("read.pdf");
        QVERIFY(PdfTools::createFromImages(scanned, {dir.filePath("scan.png")}).ok);
        QVERIFY(PdfTools::combine(mixed, {FIXTURE, scanned}).ok);
        int recognized = 0;
        QList<int> progress;
        QVERIFY(PdfTools::recognizeText(mixed, read, {}, "eng", [&](int done, int) { progress << done; }, &recognized).ok);
        QCOMPARE(recognized, 1);
        QCOMPARE(progress.last(), 1);
        auto doc = PdfOps::load(read, {}, &error);
        QCOMPARE(doc->numPages(), 3);
        QVERIFY(doc->page(2)->text(QRectF()).contains("4471"));
        // Where the words are on the picture.
        const auto hits = PdfOps::search(doc.get(), "4471");
        QCOMPARE(hits.size(), 1);
        QVERIFY(std::abs(hits[0].toObject()["rect"].toObject()["y"].toDouble() - 0.15) < 0.05);
        // The page looks the same.
        QVERIFY(std::abs(inkIn(read, 2, QRectF(0, 0, 1, 1)) - inkIn(mixed, 2, QRectF(0, 0, 1, 1))) < 0.002);
        QCOMPARE(PdfTools::recognizeText(read, dir.filePath("again.pdf"), {}, "eng").code, QString("has-text"));
    }

    void updaterReadsBuildsAndRestarts()
    {
        // What --version prints is what the window reads back from a newly
        // installed build.
        const Updater::Build mine = Updater::thisBuild();
        const Updater::Build parsed = Updater::parseVersionText(Updater::versionText());
        QCOMPARE(parsed.commit, mine.commit);
        QCOMPARE(parsed.pdfium, mine.pdfium);
        QCOMPARE(parsed.poppler, mine.poppler);
        QCOMPARE(parsed.nss, mine.nss);
        QCOMPARE(parsed.qt, mine.qt);
        const auto other = Updater::parseVersionText(
            "YuzuPDF 0.4.0 (54cbf88)\nPDFium chromium/8193\nBuilt with Poppler 26.10.0, NSS 3.131.1, Qt 6.12.0\n");
        QCOMPARE(other.commit, QString("54cbf88"));
        QCOMPARE(other.pdfium, QString("chromium/8193"));
        QCOMPARE(other.qt, QString("6.12.0"));
        // The libraries' check follows the build it's given.
        Updater::Build old = mine;
        old.poppler = "0.1.0";
        for (const auto &item : Updater::checkLibraries(old))
            if (item.name == "Poppler" && !item.current.isEmpty())
                QVERIFY(item.stale);

        // Nothing was installed over this program, so no restart.
        Updater updater;
        QSignalSpy changed(&updater, &Updater::changed);
        updater.check(true);
        QTRY_VERIFY_WITH_TIMEOUT(!updater.checking(), 20000);
        QVERIFY(!updater.restartNeeded());
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
    }

    void themeReadsAccent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        QFile colors(dir.path() + "/theme/colors.toml");
        QVERIFY(colors.open(QIODevice::WriteOnly));
        colors.write("accent = \"#112233\"\n");
        colors.close();

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
    }

    void themeFollowsHyprlandRounding()
    {
        QTemporaryDir dir;
        const QString response = dir.filePath("response.json"), command = dir.filePath("hyprctl");
        auto write = [](const QString &path, const QByteArray &data) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QVERIFY(write(command, "#!/bin/sh\ncat '" + response.toUtf8() + "'\n"));
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY(write(response, "{\"int\":0}"));

        Theme theme(dir.path(), nullptr, command);
        QCOMPARE(theme.radius(), 0);
        QVERIFY(write(response, "{\"int\":6}"));
        QTRY_COMPARE(theme.radius(), 6);
    }

    void translatorFallsBackToEnglish()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "pt-BR\n");
        write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})");
        write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorPicksPluralForms()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "ru\n");
        write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"}})");
        write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(Translator::pluralCategory("ar", 11), QString("many"));
        QCOMPARE(Translator::pluralCategory("ja", 1), QString("other"));
    }

private:
    static void write(const QString &path, const QByteArray &contents)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }
};

QTEST_MAIN(YuzuPdfTests)
#include "yuzupdf_tests.moc"
