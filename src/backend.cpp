#include "backend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>
#include <poppler-form.h>
#include <poppler-qt6.h>

#include "filepicker.h"
#include "pagerenderer.h"
#include "xfa.h"

Backend::Backend(FilePicker *picker, PageRenderer *renderer, QObject *parent)
    : QObject(parent), m_picker(picker), m_renderer(renderer)
{
    connect(m_picker, &FilePicker::picked, this, [this](const QString &tag, const QString &path) {
        if (tag == "open")
            open(path);
        else if (tag == "save")
            writeTo(path);
        else if (tag == "insert")
            insertFile(path, m_insertAfter);
    });
    connect(m_picker, &FilePicker::failed, this, [this](const QString &tag, const QString &message) {
        emit errorOccurred(message);
        if (tag == "save")
            emit saveCancelled();
    });
    connect(m_picker, &FilePicker::cancelled, this, [this](const QString &tag) {
        if (tag == "save")
            emit saveCancelled();
    });

    connect(&m_signatureWatcher, &QFutureWatcher<QVariantList>::finished, this, [this] {
        m_signatures = m_signatureWatcher.result();
        emit signaturesChanged();
    });

    connect(&m_cardWatcher, &QFutureWatcherBase::finished, this, [this] {
        const auto result = m_cardWatcher.result();
        m_card = result.first;
        m_certificates = result.second;
        m_preferred = Signer::preferredCertificate(m_certificates);
        emit cardChanged();
    });

    connect(&m_signWatcher, &QFutureWatcherBase::finished, this, [this] {
        const PdfOps::Result result = m_signWatcher.result();
        setBusy({});
        if (!result.ok) {
            QFile::remove(m_signOutput);
            emit signingFinished(false, result.error, result.code == "bad-pin");
            return;
        }
        if (!pushVersion(m_signOutput)) {
            emit signingFinished(false, tr("The signed document could not be opened."), false);
            return;
        }
        m_signedHere = true;
        emit signingFinished(true, tr("Signed. Choose where to save the signed PDF."), false);
    });
}

Backend::~Backend()
{
    m_signatureWatcher.waitForFinished();
    m_cardWatcher.waitForFinished();
    m_signWatcher.waitForFinished();
}

QString Backend::fileName() const
{
    return m_originalPath.isEmpty() ? QString() : QFileInfo(m_originalPath).fileName();
}

int Backend::pageCount() const
{
    return m_doc ? m_doc->numPages() : 0;
}

QString Backend::pdfVersion() const
{
    if (!m_doc)
        return {};
    const auto v = m_doc->getPdfVersion();
    return QString("%1.%2").arg(v.major).arg(v.minor);
}

bool Backend::xfa() const
{
    return m_doc && m_xfaKind != int(Xfa::Kind::None);
}

QString Backend::xfaKind() const
{
    if (!m_doc)
        return {};
    switch (Xfa::Kind(m_xfaKind)) {
    case Xfa::Kind::Static: return "static";
    case Xfa::Kind::Dynamic: return "dynamic";
    default: return {};
    }
}

bool Backend::encrypted() const
{
    return m_doc && m_doc->isEncrypted();
}

bool Backend::hasSignedSignatures() const
{
    for (const auto &s : m_signatures)
        if (s.toMap().value("signed").toBool())
            return true;
    return false;
}

QVariantList Backend::certificates() const
{
    QVariantList list;
    for (const auto &c : m_certificates)
        list << QVariantMap{{"nickname", c.nickname},
                            {"commonName", c.commonName},
                            {"purpose", c.purpose},
                            {"issuer", c.issuer},
                            {"email", c.email},
                            {"validTo", c.validTo},
                            {"expired", c.expired()},
                            {"signing", c.signing},
                            {"onCard", c.onCard}};
    return list;
}

QString Backend::signerName() const
{
    return m_preferred >= 0 ? m_certificates[m_preferred].commonName : QString();
}

void Backend::setBusy(const QString &text)
{
    if (m_busyText == text)
        return;
    m_busyText = text;
    emit busyChanged();
}

QString Backend::nextVersionPath()
{
    return m_work->filePath(QString("v%1.pdf").arg(++m_versionCounter));
}

void Backend::open(const QString &pathOrUrl)
{
    const QUrl url(pathOrUrl);
    const QString path = url.isLocalFile() ? url.toLocalFile() : pathOrUrl;
    QString error;
    bool locked = false;
    auto doc = PdfOps::load(path, {}, &error, &locked);
    if (!doc && !locked) {
        emit errorOccurred(error);
        return;
    }
    m_pendingPath = path;
    if (locked) {
        emit passwordRequested(false);
        return;
    }
    unlock({});
}

void Backend::chooseFile()
{
    m_picker->openPdf("open", tr("Open PDF"));
}

void Backend::unlock(const QString &password)
{
    const QString path = m_pendingPath;
    QString error;
    bool locked = false;
    auto check = PdfOps::load(path, password.toUtf8(), &error, &locked);
    if (!check) {
        if (locked)
            emit passwordRequested(true);
        else
            emit errorOccurred(error);
        return;
    }
    check.reset();

    // Work on a private copy; the original stays exactly as it was.
    auto work = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/cacsign-XXXXXX");
    if (!work->isValid()) {
        emit errorOccurred(tr("A working folder could not be made in %1.").arg(QDir::tempPath()));
        return;
    }
    const QString first = work->filePath("v0.pdf");
    if (!QFile::copy(path, first)) {
        emit errorOccurred(tr("%1 could not be read.").arg(path));
        return;
    }

    m_signatureWatcher.waitForFinished();
    m_work = std::move(work);
    m_originalPath = QFileInfo(path).absoluteFilePath();
    m_pendingPath.clear();
    m_savePath.clear();
    m_password = password.toUtf8();
    m_versions = {first};
    m_index = 0;
    m_savedIndex = 0;
    m_versionCounter = 0;
    m_signedHere = false;
    m_xfaKind = int(Xfa::kind(first, m_password));
    if (!reload()) {
        m_doc.reset();
        m_versions.clear();
        m_index = -1;
        m_lastPageCount = 0;
        emit documentChanged();
        emit pageCountChanged();
        emit historyChanged();
        return;
    }
    emit historyChanged();
    if (m_xfaKind == int(Xfa::Kind::Dynamic))
        emit notice(tr("This is a dynamic XFA form."));
}

void Backend::close()
{
    m_doc.reset();
    m_versions.clear();
    m_index = -1;
    m_originalPath.clear();
    m_signatures.clear();
    m_work.reset();
    ++m_generation;
    m_lastPageCount = 0;
    emit documentChanged();
    emit pageCountChanged();
    emit historyChanged();
    emit signaturesChanged();
}

bool Backend::reload()
{
    QString error;
    auto doc = PdfOps::load(m_versions[m_index], m_password, &error);
    if (!doc) {
        emit errorOccurred(error);
        return false;
    }
    m_doc = std::move(doc);
    ++m_generation;
    m_renderer->setSource(m_generation, m_versions[m_index], m_password);
    emit documentChanged();
    // The page list only rebuilds when the number of pages changes, so an
    // edit doesn't reset the view.
    if (pageCount() != m_lastPageCount) {
        m_lastPageCount = pageCount();
        emit pageCountChanged();
    }
    refreshSignatures();
    return true;
}

void Backend::refreshSignatures()
{
    // Verification touches NSS and can be slow on large files, so it runs
    // on its own copy of the document in the background.
    const QString path = m_versions.value(m_index);
    const QByteArray password = m_password;
    m_signatureWatcher.waitForFinished();
    m_signatureWatcher.setFuture(QtConcurrent::run([path, password] {
        Signer::ensureReady();
        QString error;
        auto doc = PdfOps::load(path, password, &error);
        return doc ? PdfOps::signatures(doc.get()).toVariantList() : QVariantList();
    }));
}

bool Backend::pushVersion(const QString &path)
{
    // A new edit drops anything that was undone.
    while (m_versions.size() > m_index + 1)
        QFile::remove(m_versions.takeLast());
    if (m_savedIndex > m_index)
        m_savedIndex = -1;
    m_versions << path;
    ++m_index;
    if (!reload()) {
        m_versions.removeLast();
        --m_index;
        reload();
        return false;
    }
    emit historyChanged();
    return true;
}

bool Backend::commit()
{
    const QString path = nextVersionPath();
    // A static XFA form gets its XFA data rewritten from the fields, so
    // Acrobat shows what was typed here.
    const bool syncXfa = m_xfaKind == int(Xfa::Kind::Static);
    const QString written = syncXfa ? path + ".fields.pdf" : path;
    auto result = PdfOps::saveWithChanges(m_doc.get(), written);
    if (result.ok && syncXfa) {
        result = Xfa::syncStatic(written, path, m_password);
        QFile::remove(written);
    }
    if (!result.ok) {
        emit errorOccurred(result.error);
        reload(); // drop the in-memory change that failed to save
        return false;
    }
    return pushVersion(path);
}

bool Backend::apply(const PdfOps::Result &result)
{
    if (!result.ok) {
        emit errorOccurred(result.error);
        reload();
        return false;
    }
    warnIfSigned();
    return commit();
}

void Backend::warnIfSigned()
{
    if (hasSignedSignatures())
        emit notice(tr("This document is signed. Changes are added after the signatures, and readers will show them as made after signing."));
}

void Backend::save()
{
    if (!m_doc)
        return;
    if (m_savePath.isEmpty())
        saveAs();
    else
        writeTo(m_savePath);
}

void Backend::saveAs()
{
    if (!m_doc)
        return;
    const QFileInfo original(m_originalPath);
    const QString suffix = m_signedHere ? "-signed" : "-edited";
    const QString suggested = m_savePath.isEmpty()
                                  ? original.absolutePath() + "/" + original.completeBaseName() + suffix + ".pdf"
                                  : m_savePath;
    m_picker->savePdf("save", tr("Save PDF"), suggested);
}

void Backend::writeTo(const QString &path)
{
    QString target = path;
    if (!target.endsWith(".pdf", Qt::CaseInsensitive))
        target += ".pdf";
    const auto result = PdfOps::atomicCopy(m_versions[m_index], target);
    if (!result.ok) {
        emit errorOccurred(result.error);
        emit saveCancelled();
        return;
    }
    m_savePath = target;
    m_savedIndex = m_index;
    emit historyChanged();
    emit saved(target);
    emit notice(tr("Saved %1").arg(QFileInfo(target).fileName()));
}

QSizeF Backend::pageSize(int page) const
{
    if (!m_doc || page < 0 || page >= m_doc->numPages())
        return {612, 792};
    auto p = m_doc->page(page);
    return p ? p->pageSizeF() : QSizeF(612, 792);
}

QVariantList Backend::fields(int page) const
{
    return m_doc ? PdfOps::fields(m_doc.get(), page).toVariantList() : QVariantList();
}

QVariantList Backend::annotations(int page) const
{
    return m_doc ? PdfOps::annotations(m_doc.get(), page).toVariantList() : QVariantList();
}

void Backend::setFieldText(int page, int id, const QString &text)
{
    std::vector<std::unique_ptr<Poppler::FormField>> holder;
    auto *field = PdfOps::findField(m_doc.get(), page, id, holder);
    if (!field || field->type() != Poppler::FormField::FormText || field->isReadOnly())
        return;
    auto *textField = static_cast<Poppler::FormFieldText *>(field);
    if (textField->text() == text)
        return;
    textField->setText(text);
    apply({});
}

void Backend::setFieldChecked(int page, int id, bool checked)
{
    std::vector<std::unique_ptr<Poppler::FormField>> holder;
    auto *field = PdfOps::findField(m_doc.get(), page, id, holder);
    if (!field || field->type() != Poppler::FormField::FormButton || field->isReadOnly())
        return;
    static_cast<Poppler::FormFieldButton *>(field)->setState(checked);
    apply({});
}

void Backend::setFieldChoice(int page, int id, int index)
{
    std::vector<std::unique_ptr<Poppler::FormField>> holder;
    auto *field = PdfOps::findField(m_doc.get(), page, id, holder);
    if (!field || field->type() != Poppler::FormField::FormChoice || field->isReadOnly())
        return;
    auto *choice = static_cast<Poppler::FormFieldChoice *>(field);
    choice->setCurrentChoices({index});
    apply({});
}

void Backend::addHighlight(int page, const QRectF &rect)
{
    if (m_doc)
        apply(PdfOps::addHighlight(m_doc.get(), page, rect, highlightColor));
}

void Backend::addNote(int page, const QPointF &at, const QString &text)
{
    if (m_doc && !text.trimmed().isEmpty())
        apply(PdfOps::addNote(m_doc.get(), page, at, text, noteColor));
}

void Backend::addFreeText(int page, const QRectF &rect, const QString &text)
{
    if (m_doc && !text.trimmed().isEmpty())
        apply(PdfOps::addFreeText(m_doc.get(), page, rect, text, "#000000"));
}

void Backend::addInk(int page, const QVariantList &strokes)
{
    if (!m_doc)
        return;
    QList<QVector<QPointF>> paths;
    for (const QVariant &stroke : strokes) {
        QVector<QPointF> path;
        for (const QVariant &point : stroke.toList())
            path << point.toPointF();
        if (path.size() > 1)
            paths << path;
    }
    if (!paths.isEmpty())
        apply(PdfOps::addInk(m_doc.get(), page, paths, inkColor));
}

void Backend::removeAnnotation(int page, int index)
{
    if (m_doc)
        apply(PdfOps::removeAnnotation(m_doc.get(), page, index));
}

void Backend::deletePage(int page)
{
    if (!m_doc)
        return;
    const QString out = nextVersionPath();
    const auto result = PdfOps::deletePages(m_versions[m_index], out, {page}, m_password);
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    pushVersion(out);
}

void Backend::rotatePage(int page, int degrees)
{
    if (!m_doc)
        return;
    const QString out = nextVersionPath();
    const auto result = PdfOps::rotatePage(m_versions[m_index], out, page, degrees, m_password);
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    pushVersion(out);
}

void Backend::movePage(int from, int to)
{
    if (!m_doc || from == to || to < 0 || to >= pageCount())
        return;
    const QString out = nextVersionPath();
    const auto result = PdfOps::movePage(m_versions[m_index], out, from, to, m_password);
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    pushVersion(out);
}

void Backend::chooseInsert(int afterPage)
{
    if (!m_doc)
        return;
    m_insertAfter = afterPage;
    m_picker->openPdf("insert", tr("Insert pages from PDF"));
}

void Backend::insertFile(const QString &path, int afterPage)
{
    if (!m_doc)
        return;
    const QString out = nextVersionPath();
    const auto result = PdfOps::insertPdf(m_versions[m_index], out, path, afterPage, m_password);
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    pushVersion(out);
}

void Backend::undo()
{
    if (!canUndo() || busy())
        return;
    --m_index;
    reload();
    emit historyChanged();
}

void Backend::redo()
{
    if (!canRedo() || busy())
        return;
    ++m_index;
    reload();
    emit historyChanged();
}

QVariantList Backend::search(const QString &text) const
{
    return m_doc ? PdfOps::search(m_doc.get(), text).toVariantList() : QVariantList();
}

void Backend::refreshCard()
{
    if (m_cardWatcher.isRunning() || m_signWatcher.isRunning())
        return;
    m_cardWatcher.setFuture(QtConcurrent::run([] {
        const auto status = Signer::cardStatus();
        Signer::ensureReady();
        return qMakePair(status, Signer::certificates());
    }));
    emit cardChanged();
}

void Backend::sign(const QVariantMap &params)
{
    if (!m_doc || busy())
        return;
    const int index = params.value("certificate", m_preferred).toInt();
    if (index < 0 || index >= m_certificates.size()) {
        emit signingFinished(false, tr("Choose a certificate first."), false);
        return;
    }

    Signer::Request request;
    request.input = m_versions[m_index];
    request.output = m_signOutput = nextVersionPath();
    request.documentPassword = m_password;
    request.nickname = m_certificates[index].nickname;
    request.pin = params.value("pin").toString();
    request.reason = params.value("reason").toString();
    request.location = params.value("location").toString();
    request.field = params.value("field").toString();
    request.page = params.value("page").toInt();
    request.rect = params.value("rect").toRectF();
    Signer::stamp(request, m_certificates[index]);

    setBusy(tr("Signing with your card…"));
    m_signWatcher.setFuture(QtConcurrent::run([request] { return Signer::sign(request); }));
}
