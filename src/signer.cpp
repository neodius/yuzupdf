#include "signer.h"
#include "signfield.h"
#include "xfa.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QSet>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cstring>
#include <poppler-converter.h>
#include <poppler-form.h>
#include <poppler-qt6.h>

// NSS has struct members named "slots", which Qt defines away.
#pragma push_macro("slots")
#undef slots
#include <cert.h>
#include <nss.h>
#include <pk11pub.h>
#include <secmod.h>
#include <prerror.h>
#include <secerr.h>
#pragma pop_macro("slots")

namespace Signer {

namespace {

// A smart card allows only a few wrong PINs before it locks, and NSS keeps
// asking its password callback for as long as the callback answers. So
// yuzupdf logs in to the card itself with exactly one attempt, and the
// callback answers at most once per signing, with that already-verified PIN.
// The one answer is for the CAC's Digital Signature key, which wants the PIN
// again right before each signature (CKA_ALWAYS_AUTHENTICATE).
QMutex pinMutex;
QByteArray armedPin;

void armPin(const QString &pin)
{
    QMutexLocker lock(&pinMutex);
    armedPin = pin.toUtf8();
}

void disarmPin()
{
    QMutexLocker lock(&pinMutex);
    armedPin.fill('\0');
    armedPin.clear();
}

struct ProcessResult {
    bool started = false;
    int code = -1;
    QString out, err;
};

ProcessResult run(const QString &program, const QStringList &args, int timeout = 15000)
{
    ProcessResult result;
    QProcess process;
    process.start(program, args);
    if (!process.waitForStarted(5000))
        return result;
    result.started = true;
    process.closeWriteChannel();
    if (!process.waitForFinished(timeout)) {
        process.kill();
        process.waitForFinished(1000);
    }
    result.code = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    result.out = QString::fromUtf8(process.readAllStandardOutput());
    result.err = QString::fromUtf8(process.readAllStandardError());
    return result;
}

QString signingErrorText(int result, const QString &detail)
{
    // PDFConverter and FormFieldSignature use separate enums with the same
    // names and order of meaning; both are mapped here by name.
    QString text;
    switch (result) {
    case 1: text = QObject::tr("That signature field is already signed."); break;
    case 4: text = QObject::tr("The certificate is no longer available. Was the card removed?"); break;
    case 5: text = QObject::tr("The signed PDF could not be written."); break;
    case 6: text = QObject::tr("Signing was cancelled."); break;
    case 7: text = QObject::tr("Wrong PIN. Cards lock after a few wrong tries, so check it before trying again."); break;
    case 8: text = QObject::tr("This card's key can't make that kind of signature."); break;
    default: text = QObject::tr("Signing failed."); break;
    }
    if (!detail.isEmpty())
        text += " (" + detail + ")";
    return text;
}

int converterCode(Poppler::PDFConverter::SigningResult r)
{
    using R = Poppler::PDFConverter;
    switch (r) {
    case R::SigningSuccess: return 0;
    case R::FieldAlreadySigned: return 1;
    case R::GenericSigningError: return 2;
    case R::InternalError: return 3;
    case R::KeyMissing: return 4;
    case R::WriteFailed: return 5;
    case R::UserCancelled: return 6;
    case R::BadPassphrase: return 7;
    case R::UnsupportedSignatureType: return 8;
    }
    return 2;
}

int fieldCode(Poppler::FormFieldSignature::SigningResult r)
{
    using R = Poppler::FormFieldSignature;
    switch (r) {
    case R::SigningSuccess: return 0;
    case R::FieldAlreadySigned: return 1;
    case R::GenericSigningError: return 2;
    case R::InternalError: return 3;
    case R::KeyMissing: return 4;
    case R::WriteFailed: return 5;
    case R::UserCancelled: return 6;
    case R::BadPassphrase: return 7;
    case R::UnsupportedSignatureType: return 8;
    }
    return 2;
}

QString detailText(const Poppler::ErrorString &error)
{
    return error.type == Poppler::ErrorStringType::UserString ? error.data.toString() : QString();
}

} // namespace

QString databaseDir()
{
    const QString overridden = qEnvironmentVariable("YUZUPDF_NSSDB");
    if (!overridden.isEmpty())
        return overridden;
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/yuzupdf/nssdb";
}

// Where distributions put PKCS#11 modules: /usr/lib (Arch), /usr/lib64
// (Fedora, openSUSE), and the multiarch directory (Debian, Ubuntu:
// /usr/lib/x86_64-linux-gnu), each directly or under pkcs11/.
QString findPkcs11Module(const QString &name)
{
    QStringList libraryDirs{"/usr/lib64", "/usr/lib"};
    for (const QString &triplet : QDir("/usr/lib").entryList({"*-linux-gnu*"}, QDir::Dirs | QDir::NoDotAndDotDot))
        libraryDirs << "/usr/lib/" + triplet;
    libraryDirs << "/usr/local/lib64" << "/usr/local/lib";
    for (const QString &dir : libraryDirs)
        for (const QString &path : {dir + "/" + name, dir + "/pkcs11/" + name})
            if (QFileInfo::exists(path))
                return path;
    return {};
}

QString openscModule()
{
    return findPkcs11Module("opensc-pkcs11.so");
}

PdfOps::Result ensureReady()
{
    static bool ready = false;
    static PdfOps::Result outcome;
    if (ready)
        return outcome;
    ready = true;

    const QString dir = databaseDir();
    const bool managed = qEnvironmentVariableIsEmpty("YUZUPDF_NSSDB");
    if (!QFileInfo::exists(dir + "/cert9.db")) {
        QDir().mkpath(dir);
        QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const auto created = run("certutil", {"-N", "-d", "sql:" + dir, "--empty-password"});
        if (!created.started || created.code != 0) {
            outcome = PdfOps::Result::failure(
                QObject::tr("The certificate database could not be created (certutil from nss): %1").arg(created.err.trimmed()));
            return outcome;
        }
    }

    // Register the card's PKCS#11 module, and the system trust store so a
    // signer's chain verifies against the roots installed on this machine
    // (DoD roots included, once they are added with `trust anchor`).
    if (managed) {
        const auto listed = run("modutil", {"-dbdir", "sql:" + dir, "-list"});
        const QString module = openscModule();
        if (!module.isEmpty() && !listed.out.contains("yuzupdf-opensc"))
            run("modutil", {"-dbdir", "sql:" + dir, "-add", "yuzupdf-opensc", "-libfile", module, "-force"});
        const QString trust = findPkcs11Module("p11-kit-trust.so");
        if (!trust.isEmpty() && !listed.out.contains("yuzupdf-trust"))
            run("modutil", {"-dbdir", "sql:" + dir, "-add", "yuzupdf-trust", "-libfile", trust, "-force"});
    }

    if (!Poppler::availableCryptoSignBackends().contains(Poppler::CryptoSignBackend::NSS)) {
        outcome = PdfOps::Result::failure(QObject::tr("This Poppler was built without NSS, so it can't sign."));
        return outcome;
    }
    Poppler::setActiveCryptoSignBackend(Poppler::CryptoSignBackend::NSS);
    Poppler::setNSSDir(dir);
    Poppler::setNSSPasswordCallback([](const char *) -> char * {
        QMutexLocker lock(&pinMutex);
        if (armedPin.isEmpty())
            return nullptr;
        char *answer = strdup(armedPin.constData());
        // One answer only: if the card turned it down, asking again would
        // just spend another try.
        armedPin.fill('\0');
        armedPin.clear();
        return answer;
    });
    return outcome;
}

CardStatus cardStatus()
{
    CardStatus status;
    if (openscModule().isEmpty()) {
        status.state = "no-tool";
        return status;
    }
    const auto listed = run("opensc-tool", {"--list-readers"}, 8000);
    if (!listed.started) {
        status.state = "no-tool";
        return status;
    }
    const QString all = listed.out + listed.err;
    if (all.contains("establish context", Qt::CaseInsensitive) || all.contains("service not available", Qt::CaseInsensitive)) {
        status.state = "no-service";
        return status;
    }
    // # Detected readers (pcsc)
    // Nr.  Card  Features  Name
    // 0    Yes             Alcor Micro AU9560 00 00
    static const QRegularExpression row(R"(^\s*\d+\s+(Yes|No)\s+(.*)$)");
    QString firstReader;
    for (const QString &line : listed.out.split('\n')) {
        const auto m = row.match(line);
        if (!m.hasMatch())
            continue;
        const QString name = m.captured(2).trimmed().remove(QRegularExpression(R"(^(PIN pad|Display|PIN pad, Display)\s+)"));
        if (firstReader.isEmpty())
            firstReader = name;
        if (m.captured(1) == "Yes") {
            status.state = "ready";
            status.reader = name;
            return status;
        }
    }
    status.reader = firstReader;
    status.state = firstReader.isEmpty() ? "no-reader" : "no-card";
    return status;
}

QList<Certificate> certificates()
{
    QList<Certificate> list;
    if (!ensureReady().ok)
        return list;
    for (const auto &info : Poppler::getAvailableSigningCertificates()) {
        if (info.certificateType() != Poppler::CertificateInfo::CertificateType::X509)
            continue;
        Certificate c;
        c.nickname = info.nickName();
        c.commonName = info.subjectInfo(Poppler::CertificateInfo::CommonName);
        // "TOKEN LABEL:Certificate label"; the internal token adds its own prefix.
        c.purpose = c.nickname.contains(':') ? c.nickname.section(':', -1) : QString();
        c.issuer = info.issuerInfo(Poppler::CertificateInfo::CommonName);
        c.email = info.subjectInfo(Poppler::CertificateInfo::EmailAddress);
        c.validFrom = info.validityStart();
        c.validTo = info.validityEnd();
        const auto usage = info.keyUsageExtensions();
        c.signing = usage == Poppler::CertificateInfo::KuNone ||
                    usage.testFlag(Poppler::CertificateInfo::KuDigitalSignature) ||
                    usage.testFlag(Poppler::CertificateInfo::KuNonRepudiation);
        c.onCard = info.keyLocation() == Poppler::CertificateInfo::KeyLocation::HardwareToken;
        list << c;
    }

    // Poppler only lists certificates whose private key it can see, and a
    // card shows its keys only after the PIN. The certificates themselves
    // are public, so read them from each card directly. (The call above has
    // already started NSS.)
    if (!NSS_IsInitialized())
        return list;
    QSet<QString> seen;
    for (const auto &c : list)
        seen.insert(c.nickname);
    PK11SlotList *tokens = PK11_GetAllTokens(CKM_INVALID_MECHANISM, PR_FALSE, PR_FALSE, nullptr);
    for (PK11SlotListElement *e = tokens ? tokens->head : nullptr; e; e = e->next) {
        if (PK11_IsInternal(e->slot) || !PK11_IsPresent(e->slot))
            continue;
        // The system trust store is a token too; it holds CAs, not yours.
        const SECMODModule *module = PK11_GetModule(e->slot);
        if (module && module->dllName && QByteArray(module->dllName).contains("p11-kit-trust"))
            continue;
        CERTCertList *certs = PK11_ListCertsInSlot(e->slot);
        for (CERTCertListNode *n = certs ? CERT_LIST_HEAD(certs) : nullptr; certs && !CERT_LIST_END(n, certs);
             n = CERT_LIST_NEXT(n)) {
            CERTCertificate *cert = n->cert;
            const QString nickname = QString::fromUtf8(cert->nickname ? cert->nickname : "");
            if (nickname.isEmpty() || seen.contains(nickname) || CERT_IsCACert(cert, nullptr))
                continue;
            // The Card Authentication key works without a PIN, for doors and
            // readers; it isn't meant to sign documents.
            if (nickname.section(':', -1).contains("Card Authentication", Qt::CaseInsensitive))
                continue;
            // Key Management certificates encrypt; they can't sign.
            const bool signing = !cert->keyUsagePresent ||
                                 (cert->keyUsage & (KU_DIGITAL_SIGNATURE | KU_NON_REPUDIATION));
            if (!signing)
                continue;
            seen.insert(nickname);
            Certificate c;
            c.nickname = nickname;
            auto take = [](char *text) {
                const QString value = QString::fromUtf8(text ? text : "");
                PORT_Free(text);
                return value;
            };
            c.commonName = take(CERT_GetCommonName(&cert->subject));
            c.issuer = take(CERT_GetCommonName(&cert->issuer));
            c.email = QString::fromUtf8(CERT_GetFirstEmailAddress(cert) ? CERT_GetFirstEmailAddress(cert) : "");
            c.purpose = nickname.section(':', -1);
            PRTime from = 0, to = 0;
            if (CERT_GetCertTimes(cert, &from, &to) == SECSuccess) {
                c.validFrom = QDateTime::fromMSecsSinceEpoch(from / 1000);
                c.validTo = QDateTime::fromMSecsSinceEpoch(to / 1000);
            }
            c.signing = true;
            c.onCard = true;
            list << c;
        }
        if (certs)
            CERT_DestroyCertList(certs);
    }
    if (tokens)
        PK11_FreeSlotList(tokens);
    return list;
}

namespace {

// Logs in to the card that holds the certificate with one PIN attempt,
// never more, and logs out again when the signing is over.
struct CardLogin {
    PK11SlotInfo *slot = nullptr;
    bool verified = false; // the card accepted this PIN just now
    ~CardLogin()
    {
        if (slot) {
            PK11_Logout(slot);
            PK11_FreeSlot(slot);
        }
    }

    PdfOps::Result login(const QString &nickname, const QString &pin)
    {
        if (!nickname.contains(':'))
            return {}; // a certificate in the database itself, no card
        const QByteArray token = nickname.section(':', 0, -2).toUtf8();
        slot = PK11_FindSlotByName(token.constData());
        if (!slot || PK11_IsInternal(slot) || !PK11_NeedLogin(slot) || PK11_IsLoggedIn(slot, nullptr))
            return {};
        if (pin.isEmpty())
            return PdfOps::Result::failure(QObject::tr("Enter your card PIN."), "bad-pin");
        QByteArray secret = pin.toUtf8();
        const SECStatus status = PK11_CheckUserPassword(slot, secret.constData());
        secret.fill('\0');
        if (status == SECSuccess) {
            verified = true;
            return {};
        }
        const PRErrorCode code = PORT_GetError();
        PK11_FreeSlot(slot);
        slot = nullptr;
        if (code == SEC_ERROR_LOCKED_PASSWORD)
            return PdfOps::Result::failure(QObject::tr("Your card's PIN is locked after too many wrong tries. Your security office (or a RAPIDS/ID card office) can reset it."), "locked");
        if (code == SEC_ERROR_BAD_PASSWORD)
            return PdfOps::Result::failure(QObject::tr("Wrong PIN. Cards lock after a few wrong tries, so check it before trying again."), "bad-pin");
        return PdfOps::Result::failure(QObject::tr("The card didn't accept the login (%1). Is it still inserted?")
                                           .arg(QString::fromUtf8(PR_ErrorToName(code))), "sign");
    }
};

} // namespace

int preferredCertificate(const QList<Certificate> &list)
{
    int best = -1, bestScore = -1;
    for (int i = 0; i < list.size(); ++i) {
        const Certificate &c = list[i];
        int score = 0;
        if (!c.expired())
            score += 8;
        // DoD guidance for signing forms is the identity certificate (PIV
        // Authentication, issued by a DOD ID CA), not the email one ("Digital
        // Signature", issued by a DOD EMAIL CA).
        if (c.purpose.contains("PIV Authentication", Qt::CaseInsensitive) || c.issuer.contains(" ID CA", Qt::CaseInsensitive))
            score += 4;
        if (c.signing)
            score += 2;
        if (c.onCard)
            score += 1;
        if (score > bestScore) {
            best = i;
            bestScore = score;
        }
    }
    return best;
}

PdfOps::Result sign(const Request &request)
{
    const auto ready = ensureReady();
    if (!ready.ok)
        return ready;

    if (!request.xfaField.isEmpty()) {
        Request inField = request;
        inField.input = request.output + ".field.pdf";
        inField.field = request.xfaField;
        inField.xfaField.clear();
        inField.fitTo = request.xfaRect.size();
        auto added = Xfa::addSignatureField(request.input, inField.input, request.documentPassword, request.xfaField,
                                            request.xfaPage, request.xfaRect);
        if (added.ok)
            added = sign(inField);
        QFile::remove(inField.input);
        return added;
    }

    QString error;
    auto doc = PdfOps::load(request.input, request.documentPassword, &error);
    if (!doc)
        return PdfOps::Result::failure(error);

    Poppler::PDFConverter::NewSignatureData data;
    data.setCertNickname(request.nickname);
    // The PIN never goes to Poppler, which could retry it; see CardLogin.
    data.setReason(request.reason);
    data.setLocation(request.location);
    data.setSignatureLeftText(request.leftText);
    data.setSignatureText(request.text);
    // With a picture, the picture is the whole look (it carries the details
    // itself); Poppler still needs some text to draw it, so a space.
    if (!request.imagePath.isEmpty()) {
        data.setImagePath(request.imagePath);
        data.setSignatureLeftText(QString());
        data.setSignatureText(" ");
    }
    double fontSize = 8, leftFontSize = 13;
    if (!request.fitTo.isEmpty()) {
        // Poppler gives each text half the box, a line to 1.2 of its size,
        // and glyphs about half (details) and 0.6 (name) of it wide.
        auto fit = [&](const QString &text, double size, double width) {
            const QStringList lines = text.split('\n');
            qsizetype longest = 1;
            for (const QString &line : lines)
                longest = qMax(longest, line.size());
            size = qMin(size, request.fitTo.height() * 0.9 / (lines.size() * 1.2));
            return qMax(3.0, qMin(size, request.fitTo.width() / 2 / (longest * width)));
        };
        fontSize = fit(request.text, fontSize, 0.5);
        leftFontSize = fit(request.leftText, leftFontSize, 0.6);
    }
    data.setFontSize(fontSize);
    data.setLeftFontSize(leftFontSize);
    data.setFontColor(Qt::black);
    data.setBorderColor(Qt::black);
    data.setBorderWidth(0);
    data.setBackgroundColor(Qt::transparent);
    if (!request.documentPassword.isEmpty()) {
        data.setDocumentOwnerPassword(request.documentPassword);
        data.setDocumentUserPassword(request.documentPassword);
    }
    // adbe.pkcs7.detached is what Acrobat makes with a CAC and what every
    // reader verifies.
    data.setRequestedSignatureType(Poppler::SMimeSignatureType::adbe_pkcs7_detached);

    CardLogin card;
    const auto loggedIn = card.login(request.nickname, request.pin);
    if (!loggedIn.ok)
        return loggedIn;
    // Only a PIN the card just accepted is ever armed.
    if (card.verified)
        armPin(request.pin);
    auto disarm = qScopeGuard([] { disarmPin(); });

    // poppler-qt6 draws pictures only into new boxes; an existing field with
    // a picture goes through Poppler's core API instead.
    if (!request.field.isEmpty() && !request.imagePath.isEmpty())
        return signFieldWithImage(request);

    if (!request.field.isEmpty()) {
        for (int i = 0; i < doc->numPages(); ++i) {
            auto page = doc->page(i);
            for (auto &field : page->formFields()) {
                if (field->type() != Poppler::FormField::FormSignature || field->fullyQualifiedName() != request.field)
                    continue;
                auto *signature = static_cast<Poppler::FormFieldSignature *>(field.get());
                const int code = fieldCode(signature->sign(request.output, data));
                if (code != 0)
                    return PdfOps::Result::failure(signingErrorText(code, detailText(signature->lastSigningErrorDetails())),
                                                   code == 7 ? "bad-pin" : "sign");
                return {};
            }
        }
        return PdfOps::Result::failure(QObject::tr("There is no signature field named %1.").arg(request.field));
    }

    if (request.page < 0 || request.page >= doc->numPages())
        return PdfOps::Result::failure(QObject::tr("There is no page %1.").arg(request.page + 1));

    // A new field needs a name no other field has.
    QStringList names;
    for (const auto &value : PdfOps::fields(doc.get()))
        names << value.toObject().value("name").toString();
    int n = 1;
    while (names.contains(QString("Signature%1").arg(n)))
        ++n;

    data.setPage(request.page);
    data.setBoundingRectangle(request.rect.isNull() ? QRectF(0, 0, 0, 0) : request.rect.normalized());
    data.setFieldPartialName(QString("Signature%1").arg(n));

    auto converter = doc->pdfConverter();
    converter->setOutputFileName(request.output);
    if (!converter->sign(data)) {
        const int code = converterCode(converter->lastSigningResult());
        return PdfOps::Result::failure(signingErrorText(code, detailText(converter->lastSigningErrorDetails())),
                                       code == 7 ? "bad-pin" : "sign");
    }
    return {};
}

void stamp(Request &request, const Certificate &certificate)
{
    const QString name = certificate.commonName.isEmpty() ? certificate.nickname : certificate.commonName;
    const QDateTime now = QDateTime::currentDateTime();
    const int offset = now.offsetFromUtc() / 60;
    const QString zone = QString("%1%2'%3'").arg(offset < 0 ? '-' : '+')
                             .arg(std::abs(offset) / 60, 2, 10, QChar('0'))
                             .arg(std::abs(offset) % 60, 2, 10, QChar('0'));
    QStringList lines{QObject::tr("Digitally signed by %1").arg(name),
                      QObject::tr("Date: %1").arg(now.toString("yyyy.MM.dd HH:mm:ss ") + zone)};
    if (!request.reason.isEmpty())
        lines << QObject::tr("Reason: %1").arg(request.reason);
    if (!request.location.isEmpty())
        lines << QObject::tr("Location: %1").arg(request.location);
    // DoD names end in the EDIPI (DOE.JANE.Q.1234567890); breaking before it
    // keeps the name from wrapping mid-number in the stamp.
    const int dot = name.lastIndexOf('.');
    request.leftText = dot > 0 && dot < name.size() - 1 ? name.left(dot + 1) + '\n' + name.mid(dot + 1) : name;
    request.text = lines.join('\n');
}

} // namespace Signer
