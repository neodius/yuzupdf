#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <poppler-qt6.h>

#include "backend.h"
#include "filepicker.h"
#include "pagerenderer.h"
#include "pdfops.h"
#include "signer.h"
#include "theme.h"
#include "translator.h"
#include "xfa.h"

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

class CacsignTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_nss;
    bool m_canSign = false;

private slots:
    void initTestCase()
    {
        // A throwaway NSS database with a self-signed "CAC" certificate
        // stands in for the card; cacsign reads CACSIGN_NSSDB before NSS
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
        qputenv("CACSIGN_NSSDB", db.toUtf8());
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
        QCOMPARE(PdfOps::annotations(reread.get(), 1).size(), 1);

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
        list[0].purpose = "Certificate for PIV Authentication";
        list[0].signing = true;
        list[1].purpose = "Certificate for Digital Signature";
        list[1].signing = true;
        list[2].purpose = "Certificate for Key Encipherment";
        for (auto &c : list)
            c.validTo = QDateTime::currentDateTime().addYears(1);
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

QTEST_MAIN(CacsignTests)
#include "cacsign_tests.moc"
