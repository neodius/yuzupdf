#include "signer.h"

#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cstring>
#include <poppler-converter.h>
#include <poppler-form.h>
#include <poppler-qt6.h>

namespace Signer {

namespace {

// NSS asks for the token PIN through a callback as well as taking it from
// the signature data; both read the PIN for the signing in progress.
QMutex pinMutex;
QByteArray pendingPin;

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
    const QString overridden = qEnvironmentVariable("CACSIGN_NSSDB");
    if (!overridden.isEmpty())
        return overridden;
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/cacsign/nssdb";
}

QString openscModule()
{
    for (const QString &path : {QStringLiteral("/usr/lib/opensc-pkcs11.so"),
                                QStringLiteral("/usr/lib/pkcs11/opensc-pkcs11.so"),
                                QStringLiteral("/usr/lib64/opensc-pkcs11.so")})
        if (QFileInfo::exists(path))
            return path;
    return {};
}

PdfOps::Result ensureReady()
{
    static bool ready = false;
    static PdfOps::Result outcome;
    if (ready)
        return outcome;
    ready = true;

    const QString dir = databaseDir();
    const bool managed = qEnvironmentVariableIsEmpty("CACSIGN_NSSDB");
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
        if (!module.isEmpty() && !listed.out.contains("cacsign-opensc"))
            run("modutil", {"-dbdir", "sql:" + dir, "-add", "cacsign-opensc", "-libfile", module, "-force"});
        const QString trust = "/usr/lib/pkcs11/p11-kit-trust.so";
        if (QFileInfo::exists(trust) && !listed.out.contains("cacsign-trust"))
            run("modutil", {"-dbdir", "sql:" + dir, "-add", "cacsign-trust", "-libfile", trust, "-force"});
    }

    if (!Poppler::availableCryptoSignBackends().contains(Poppler::CryptoSignBackend::NSS)) {
        outcome = PdfOps::Result::failure(QObject::tr("This Poppler was built without NSS, so it can't sign."));
        return outcome;
    }
    Poppler::setActiveCryptoSignBackend(Poppler::CryptoSignBackend::NSS);
    Poppler::setNSSDir(dir);
    Poppler::setNSSPasswordCallback([](const char *) -> char * {
        QMutexLocker lock(&pinMutex);
        return pendingPin.isEmpty() ? nullptr : strdup(pendingPin.constData());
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
    return list;
}

int preferredCertificate(const QList<Certificate> &list)
{
    int best = -1, bestScore = -1;
    for (int i = 0; i < list.size(); ++i) {
        const Certificate &c = list[i];
        int score = 0;
        if (!c.expired())
            score += 8;
        if (c.purpose.contains("Digital Signature", Qt::CaseInsensitive) || c.purpose.contains("Signature", Qt::CaseInsensitive))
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

    QString error;
    auto doc = PdfOps::load(request.input, request.documentPassword, &error);
    if (!doc)
        return PdfOps::Result::failure(error);

    Poppler::PDFConverter::NewSignatureData data;
    data.setCertNickname(request.nickname);
    data.setPassword(request.pin);
    data.setReason(request.reason);
    data.setLocation(request.location);
    data.setSignatureLeftText(request.leftText);
    data.setSignatureText(request.text);
    data.setFontSize(8);
    data.setLeftFontSize(13);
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

    {
        QMutexLocker lock(&pinMutex);
        pendingPin = request.pin.toUtf8();
    }
    auto clearPin = qScopeGuard([] {
        QMutexLocker lock(&pinMutex);
        pendingPin.fill('\0');
        pendingPin.clear();
    });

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
