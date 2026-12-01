#include "backend.h"

#include <QDir>
#include <QSet>
#include <QPainter>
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
#include "xfaengine.h"
#include "pdftools.h"
#include "signfield.h"
#include "annotedit.h"
#include <cmath>
#include <QLocale>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <QImage>
#include <QTimer>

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
        else if (tag == "signature-image")
            emit signatureImagePicked(path);
        else if (tag == "extract")
            writeExtract(path);
        else if (tag == "split")
            writeSplit(path);
        else if (tag == "export-text")
            writeText(path);
        else if (tag == "export-images")
            writeImages(path);
    });
    connect(m_picker, &FilePicker::pickedMany, this, [this](const QString &tag, const QStringList &paths) {
        if (tag == "new-images")
            createFromImages(paths, m_newPaper);
        else if (tag == "combine")
            combine(paths);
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
        // On a dynamic form the signatures belong in the form's own boxes:
        // each box, with the signature made into it where there is one,
        // then any signatures without a box.
        if (dynamicXfa()) {
            QVariantList merged;
            QSet<QString> boxed;
            for (const QVariant &value : xfaSignatureFields(-1)) {
                QVariantMap box = value.toMap();
                const QString name = box.value("name").toString();
                boxed.insert(name);
                for (const QVariant &s : std::as_const(m_signatures)) {
                    QVariantMap signature = s.toMap();
                    if (signature.value("name").toString() != name)
                        continue;
                    signature["page"] = box.value("page");
                    signature["rect"] = box.value("rect");
                    box = signature;
                    break;
                }
                merged << box;
            }
            for (const QVariant &s : std::as_const(m_signatures))
                if (!boxed.contains(s.toMap().value("name").toString()))
                    merged << s;
            m_signatures = merged;
            ++m_xfaRevision; // the page images draw the signatures in
            emit xfaRevisionChanged();
        }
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
    m_engine.reset();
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
    if (dynamicXfa() && m_engine && m_engine->isOpen())
        return m_engine->pageCount();
    return m_doc ? m_doc->numPages() : 0;
}

bool Backend::dynamicXfa() const
{
    return m_doc && m_xfaKind == int(Xfa::Kind::Dynamic);
}

bool Backend::xfaFocused() const
{
    return m_engine && m_engine->hasFocus();
}

QImage Backend::renderXfa(int page, int width)
{
    if (!m_engine || !m_engine->isOpen())
        return {};
    QImage image = m_engine->render(page, width);
    // PDFium draws a signature field as an empty box; a signed one gets the
    // look its AcroForm field was signed with, as Acrobat shows it.
    QPainter painter;
    for (const QVariant &value : xfaSignatureFields(page)) {
        const QVariantMap field = value.toMap();
        if (!field.value("signed").toBool())
            continue;
        const QVariantMap r = field.value("rect").toMap();
        const QRectF box(r.value("x").toDouble() * image.width(), r.value("y").toDouble() * image.height(),
                         r.value("w").toDouble() * image.width(), r.value("h").toDouble() * image.height());
        const QSize size = box.size().toSize();
        const QString name = field.value("name").toString();
        const QString key = QString("%1\n%2\n%3x%4").arg(m_versions.value(m_index), name).arg(size.width()).arg(size.height());
        if (!m_appearances.contains(key)) {
            if (m_appearances.size() > 64)
                m_appearances.clear();
            m_appearances.insert(key, Xfa::fieldAppearance(m_versions.value(m_index), m_password, name, size));
        }
        const QImage &look = m_appearances[key];
        if (look.isNull())
            continue;
        if (!painter.isActive())
            painter.begin(&image);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(box, look);
    }
    return image;
}

QVariantList Backend::xfaSignatureFields(int page) const
{
    QVariantList out;
    if (!dynamicXfa() || !m_engine || !m_engine->isOpen())
        return out;
    QSet<QString> signedNames;
    for (const QVariant &s : m_signatures)
        if (s.toMap().value("signed").toBool())
            signedNames.insert(s.toMap().value("name").toString());
    int id = 0;
    for (const auto &f : m_engine->signatureFields()) {
        ++id;
        if (page >= 0 && f.page != page)
            continue;
        const QSizeF size = m_engine->pageSize(f.page);
        // userSig[0] of form1[0].page1[0].Part1[0].userSig[0].userSig[0]
        const QString label = f.name.section('.', -1).section('[', 0, 0);
        out << QVariantMap{{"page", f.page},
                           {"id", -id},
                           {"kind", "signature"},
                           {"name", f.name},
                           {"label", label},
                           {"readOnly", false},
                           {"visible", true},
                           {"signed", signedNames.contains(f.name)},
                           {"rect", QVariantMap{{"x", f.rect.x() / size.width()},
                                                {"y", f.rect.y() / size.height()},
                                                {"w", f.rect.width() / size.width()},
                                                {"h", f.rect.height() / size.height()}}}};
    }
    return out;
}

bool Backend::openEngine(const QString &path)
{
    if (!m_engine) {
        m_engine = std::make_unique<XfaEngine>();
        connect(m_engine.get(), &XfaEngine::invalidated, this, [this] {
            ++m_xfaRevision;
            emit xfaRevisionChanged();
        });
        // PDFium doesn't report XFA field commits, so leaving a field is
        // the cue: the form is written out and kept as a version when its
        // data changed. The delay lets the form's own scripts (calculations,
        // validation) run first.
        connect(m_engine.get(), &XfaEngine::focusChanged, this, [this](bool focused) {
            if (!focused)
                QTimer::singleShot(0, this, &Backend::commitEngine);
        });
        connect(m_engine.get(), &XfaEngine::alert, this, [this](const QString &title, const QString &message) {
            emit notice(title.isEmpty() ? message : title + ": " + message);
        });
        connect(m_engine.get(), &XfaEngine::focusChanged, this, &Backend::xfaFocusChanged);
        connect(m_engine.get(), &XfaEngine::cursorChanged, this, [this](int shape) {
            if (shape != m_xfaCursor) {
                m_xfaCursor = shape;
                emit xfaCursorChanged();
            }
        });
    }
    QString error;
    if (!m_engine->open(path, m_password, &error)) {
        emit errorOccurred(error);
        m_enginePath.clear();
        return false;
    }
    m_enginePath = path;
    // PDFium writes the XFA data in its own layout, so changes are measured
    // against what it writes for the version just opened, not the file's
    // original bytes.
    const QString probe = m_work->filePath("baseline.pdf");
    m_engineBaseline = m_engine->save(probe, true, &error) ? Xfa::datasets(probe, m_password) : QByteArray();
    QFile::remove(probe);
    ++m_xfaRevision;
    emit xfaRevisionChanged();
    return true;
}

void Backend::commitEngine()
{
    if (!m_engine || !m_engine->isOpen() || m_versions.isEmpty())
        return;
    // A field the pointer has left may not have committed yet (XFA commits
    // on the release, which can arrive after this runs); make it.
    m_engine->killFocus();
    const QString written = m_work->filePath("engine.pdf");
    QString error;
    // Always appended, so earlier signatures stay valid.
    if (!m_engine->save(written, true, &error)) {
        emit errorOccurred(error);
        return;
    }
    // Only a change to the form's data makes a new version.
    const QByteArray data = Xfa::datasets(written, m_password);
    if (data == m_engineBaseline) {
        QFile::remove(written);
        return;
    }
    const QString path = nextVersionPath();
    const auto result = Xfa::finishPdfiumSave(written, path, m_password);
    QFile::remove(written);
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    m_engineBaseline = data;
    m_enginePath = path; // the engine already holds this state
    pushVersion(path);
}

bool Backend::refuseOnDynamicXfa()
{
    if (!dynamicXfa())
        return false;
    emit errorOccurred(tr("The pages of a dynamic XFA form come from the form itself; they can't be changed here."));
    return true;
}

void Backend::xfaMouse(int page, const QString &kind, double x, double y, int button, int modifiers)
{
    if (!m_engine || !m_engine->isOpen())
        return;
    const auto mods = Qt::KeyboardModifiers(modifiers);
    const auto b = Qt::MouseButton(button);
    if (kind == "press")
        m_engine->mousePress(page, x, y, b, mods);
    else if (kind == "release")
        m_engine->mouseRelease(page, x, y, b, mods);
    else if (kind == "double")
        m_engine->mouseDoubleClick(page, x, y, mods);
    else
        m_engine->mouseMove(page, x, y, mods);
}

bool Backend::xfaKey(int page, int key, const QString &text, int modifiers)
{
    return m_engine && m_engine->key(page, key, text, Qt::KeyboardModifiers(modifiers));
}

void Backend::xfaKillFocus()
{
    if (m_engine)
        m_engine->killFocus();
    commitEngine();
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
    if (adopt(path, password.toUtf8()))
        emit historyChanged();
}

bool Backend::adopt(const QString &path, const QByteArray &password)
{
    // Work on a private copy; the original stays exactly as it was.
    auto work = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/yuzupdf-XXXXXX");
    if (!work->isValid()) {
        emit errorOccurred(tr("A working folder could not be made in %1.").arg(QDir::tempPath()));
        return false;
    }
    const QString first = work->filePath("v0.pdf");
    if (!QFile::copy(path, first)) {
        emit errorOccurred(tr("%1 could not be read.").arg(path));
        return false;
    }

    m_signatureWatcher.waitForFinished();
    m_work = std::move(work);
    m_originalPath = QFileInfo(path).absoluteFilePath();
    m_pendingPath.clear();
    m_savePath.clear();
    m_password = password;
    m_versions = {first};
    m_versionPasswords = {password};
    m_untitled = false;
    m_index = 0;
    m_savedIndex = 0;
    m_versionCounter = 0;
    m_signedHere = false;
    m_xfaKind = int(Xfa::kind(first, m_password));
    m_enginePath.clear();
    if (m_engine)
        m_engine->close();
    if (!reload()) {
        m_doc.reset();
        m_versions.clear();
        m_index = -1;
        m_lastPageCount = 0;
        emit documentChanged();
        emit pageCountChanged();
        emit historyChanged();
        return false;
    }
    return true;
}

void Backend::close()
{
    if (m_engine)
        m_engine->close();
    m_enginePath.clear();
    m_doc.reset();
    m_versions.clear();
    m_versionPasswords.clear();
    m_untitled = false;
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
    m_password = m_versionPasswords.value(m_index, m_password);
    QString error;
    auto doc = PdfOps::load(m_versions[m_index], m_password, &error);
    if (!doc) {
        emit errorOccurred(error);
        return false;
    }
    m_doc = std::move(doc);
    // A dynamic XFA form is shown and filled by PDFium; Poppler keeps the
    // file for signing and signatures.
    if (m_xfaKind == int(Xfa::Kind::Dynamic) && m_enginePath != m_versions[m_index] && !openEngine(m_versions[m_index])) {
        m_xfaKind = int(Xfa::Kind::None);
        emit notice(tr("This dynamic XFA form couldn't be laid out; its placeholder pages are shown instead."));
    }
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

bool Backend::pushVersion(const QString &path, const QByteArray *password)
{
    // A new edit drops anything that was undone.
    while (m_versions.size() > m_index + 1) {
        QFile::remove(m_versions.takeLast());
        m_versionPasswords.removeLast();
    }
    if (m_savedIndex > m_index)
        m_savedIndex = -1;
    m_versions << path;
    m_versionPasswords << (password ? *password : m_password);
    ++m_index;
    if (!reload()) {
        m_versions.removeLast();
        m_versionPasswords.removeLast();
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
    xfaKillFocus(); // a field being typed in counts
    if (m_savePath.isEmpty())
        saveAs();
    else
        writeTo(m_savePath);
}

void Backend::saveAs()
{
    if (!m_doc)
        return;
    xfaKillFocus();
    const QFileInfo original(m_originalPath);
    const QString suffix = m_signedHere ? "-signed" : "-edited";
    const QString suggested = !m_savePath.isEmpty() ? m_savePath
                              : m_untitled          ? m_originalPath
                                                    : original.absolutePath() + "/" + original.completeBaseName() + suffix + ".pdf";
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
    if (m_untitled) {
        // A new document takes the name it's first saved under.
        m_untitled = false;
        m_originalPath = QFileInfo(target).absoluteFilePath();
        emit documentChanged();
    }
    emit historyChanged();
    emit saved(target);
    emit notice(tr("Saved %1").arg(QFileInfo(target).fileName()));
}

QSizeF Backend::pageSize(int page) const
{
    if (dynamicXfa() && m_engine && m_engine->isOpen())
        return m_engine->pageSize(page);
    if (!m_doc || page < 0 || page >= m_doc->numPages())
        return {612, 792};
    auto p = m_doc->page(page);
    return p ? p->pageSizeF() : QSizeF(612, 792);
}

QVariantList Backend::fields(int page) const
{
    if (dynamicXfa())
        return xfaSignatureFields(page); // PDFium handles every other field itself
    return m_doc ? PdfOps::fields(m_doc.get(), page).toVariantList() : QVariantList();
}

QVariantList Backend::annotations(int page) const
{
    if (!m_doc || dynamicXfa())
        return {};
    QVariantList list = PdfOps::annotations(m_doc.get(), page).toVariantList();
    // Moved or turned ones: their unrotated box and their rotation.
    const QString version = m_versions.value(m_index);
    if (m_extrasVersion != version) {
        m_extras.clear();
        m_extrasVersion = version;
    }
    if (!m_extras.contains(page)) {
        QVariantMap byName;
        const auto extras = AnnotEdit::extras(version, m_password, page);
        for (auto it = extras.begin(); it != extras.end(); ++it)
            byName.insert(it.key(), QVariantMap{{"rotation", it.value().rotation},
                                                {"box", QVariantMap{{"x", it.value().box.x()}, {"y", it.value().box.y()},
                                                                    {"w", it.value().box.width()}, {"h", it.value().box.height()}}}});
        m_extras.insert(page, byName);
    }
    const QVariantMap byName = m_extras.value(page);
    for (QVariant &value : list) {
        QVariantMap a = value.toMap();
        const QVariantMap extra = byName.value(a.value("name").toString()).toMap();
        a["rotation"] = extra.value("rotation", 0.0);
        a["box"] = extra.contains("box") ? extra.value("box") : a.value("rect");
        // What can be done with it once placed.
        const QString type = a.value("type").toString();
        const bool note = type == "text" && !a.value("textBox").toBool();
        a["movable"] = type != "highlight";
        a["resizable"] = type != "highlight" && !note;
        a["rotatable"] = type != "highlight" && !note;
        value = a;
    }
    return list;
}

void Backend::transformAnnotation(int page, int index, const QRectF &box, double rotation)
{
    if (!m_doc || busy() || refuseOnDynamicXfa())
        return;
    QRectF from;
    for (const QVariant &v : annotations(page)) {
        const QVariantMap a = v.toMap();
        if (a.value("index").toInt() != index)
            continue;
        const QVariantMap b = a.value("box").toMap();
        from = QRectF(b.value("x").toDouble(), b.value("y").toDouble(), b.value("w").toDouble(), b.value("h").toDouble());
    }
    if (from.isNull()) {
        emit errorOccurred(tr("That annotation is gone."));
        return;
    }
    // Annotations without a name of their own get one first, through
    // Poppler's core API, and the move starts from that copy.
    const QString named = m_work->filePath("named.pdf");
    bool renamed = false;
    auto result = AnnotEdit::nameUnnamed(m_versions.value(m_index), named, m_password, page, &renamed);
    std::unique_ptr<Poppler::Document> namedDoc;
    if (result.ok && renamed) {
        QString error;
        namedDoc = PdfOps::load(named, m_password, &error);
        if (!namedDoc)
            result = PdfOps::Result::failure(error);
    }
    Poppler::Document *doc = namedDoc ? namedDoc.get() : m_doc.get();
    QString name;
    if (result.ok)
        result = PdfOps::prepareReshape(doc, page, index, from, box.normalized(), &name);
    if (!result.ok) {
        QFile::remove(named);
        emit errorOccurred(result.error);
        reload();
        return;
    }
    warnIfSigned();
    const QString staged = m_work->filePath("reshape.pdf");
    result = PdfOps::saveWithChanges(doc, staged);
    namedDoc.reset();
    QFile::remove(named);
    const QString out = nextVersionPath();
    if (result.ok)
        result = AnnotEdit::place(staged, out, m_password, page, name, box.normalized(), std::fmod(rotation, 360.0));
    QFile::remove(staged);
    if (!result.ok) {
        QFile::remove(out);
        emit errorOccurred(result.error);
        reload();
        return;
    }
    pushVersion(out);
}

QVariantMap Backend::watermarkFrame(int page) const
{
    if (!m_doc || dynamicXfa() || page < 0 || page >= pageCount())
        return {};
    const QString version = m_versions.value(m_index);
    if (m_marksVersion != version) {
        m_marksVersion = version;
        m_marks = marks();
    }
    for (const QVariant &v : std::as_const(m_marks)) {
        const QVariantMap m = v.toMap();
        if (m.value("kind").toString() != "watermark")
            continue;
        const QVariantMap s = m.value("settings").toMap();
        PdfTools::Watermark mark;
        mark.text = s.value("text").toString();
        mark.fontSize = s.value("fontSize").toDouble();
        mark.angle = s.value("angle").toDouble();
        mark.offset = QPointF(s.value("offsetX").toDouble(), s.value("offsetY").toDouble());
        QString error;
        const QString pages = s.value("pages").toString();
        if (!pages.isEmpty() && !PdfTools::parsePages(pages, pageCount(), &error).contains(page))
            return {};
        const QSizeF size = pageSize(page);
        const auto layout = PdfTools::layoutWatermark(mark, size);
        const double w = layout.block.width() / size.width(), h = layout.block.height() / size.height();
        return {{"x", layout.centre.x() / size.width() - w / 2}, {"y", layout.centre.y() / size.height() - h / 2},
                {"w", w}, {"h", h}, {"rotation", -mark.angle}, {"settings", s}};
    }
    return {};
}

void Backend::transformWatermark(int page, const QRectF &box, double rotation)
{
    const QVariantMap frame = watermarkFrame(page);
    if (frame.isEmpty())
        return;
    QVariantMap settings = frame.value("settings").toMap();
    // The font grows with the box; the middle and the angle go where they
    // were put. Every page with the watermark follows.
    const QSizeF size = pageSize(page);
    PdfTools::Watermark mark;
    mark.text = settings.value("text").toString();
    mark.fontSize = settings.value("fontSize").toDouble();
    mark.angle = settings.value("angle").toDouble();
    mark.offset = QPointF(settings.value("offsetX").toDouble(), settings.value("offsetY").toDouble());
    const auto layout = PdfTools::layoutWatermark(mark, size);
    const double scale = box.width() * size.width() / std::max(1.0, layout.block.width());
    settings["fontSize"] = std::clamp(layout.fontSize * scale, 4.0, 600.0);
    settings["offsetX"] = box.center().x() - 0.5;
    settings["offsetY"] = box.center().y() - 0.5;
    double angle = -std::fmod(rotation, 360.0);
    settings["angle"] = angle;
    settings["quiet"] = true;
    addWatermark(settings);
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

void Backend::addHighlight(int page, const QRectF &rect, const QString &color, const QString &kind)
{
    if (m_doc)
        apply(PdfOps::addHighlight(m_doc.get(), page, rect, color, kind));
}

void Backend::addNote(int page, const QPointF &at, const QString &text, const QString &color)
{
    if (m_doc && !text.trimmed().isEmpty())
        apply(PdfOps::addNote(m_doc.get(), page, at, text, color));
}

void Backend::addFreeText(int page, const QRectF &rect, const QString &text, const QString &color, double fontSize)
{
    if (m_doc && !text.trimmed().isEmpty())
        apply(PdfOps::addFreeText(m_doc.get(), page, rect, text, color, fontSize));
}

void Backend::verifySignatures()
{
    if (m_doc)
        refreshSignatures();
}

void Backend::addInk(int page, const QVariantList &strokes, const QString &color, double width)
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
        apply(PdfOps::addInk(m_doc.get(), page, paths, color, width));
}

void Backend::removeAnnotation(int page, int index)
{
    if (m_doc)
        apply(PdfOps::removeAnnotation(m_doc.get(), page, index));
}

void Backend::deletePage(int page)
{
    if (!m_doc || refuseOnDynamicXfa())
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
    if (!m_doc || refuseOnDynamicXfa())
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
    if (!m_doc || from == to || to < 0 || to >= pageCount() || refuseOnDynamicXfa())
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
    if (!m_doc || refuseOnDynamicXfa())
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
    commitEngine();
    if (!canUndo() || busy())
        return;
    --m_index;
    reload();
    emit historyChanged();
}

void Backend::redo()
{
    commitEngine();
    if (!canRedo() || busy())
        return;
    ++m_index;
    reload();
    emit historyChanged();
}

QVariantList Backend::search(const QString &text) const
{
    return m_doc && !dynamicXfa() ? PdfOps::search(m_doc.get(), text).toVariantList() : QVariantList();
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
    xfaKillFocus();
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
    // A dynamic form's pages come from its template, so a stamp on the
    // placeholder page would never show: the signature goes into one of
    // the form's own signature fields, or without a stamp when it has none.
    if (dynamicXfa()) {
        for (const auto &f : m_engine ? m_engine->signatureFields() : QList<XfaEngine::SignatureField>()) {
            if (f.name != request.field)
                continue;
            request.xfaField = f.name;
            request.xfaPage = f.page;
            request.xfaRect = f.rect;
        }
        request.page = 0;
        request.rect = QRectF();
        request.field.clear();
    }
    Signer::stamp(request, m_certificates[index]);

    // A typed, drawn, or imported look: the signature beside the details,
    // composed at the box's size and drawn as the box's picture.
    const QString look = params.value("look").toString();
    if (!request.rect.isNull() || !request.field.isEmpty() || !request.xfaField.isEmpty()) {
        if (!look.isEmpty() && look != "standard") {
            if (!m_looks.ready(look)) {
                emit signingFinished(false, tr("Set up your signature's look first (Sign, then Set up)."), false);
                return;
            }
            int page = 0;
            QRectF box;
            QString error;
            if (!signatureBox(params, &page, &box, &error)) {
                emit signingFinished(false, error, false);
                return;
            }
            const QSizeF points = pageSize(page);
            const QSizeF size(box.width() * points.width(), box.height() * points.height());
            request.imagePath = m_work->filePath(QString("look-%1.png").arg(++m_versionCounter));
            if (!m_looks.cardAppearance(look, size, request.text).save(request.imagePath, "PNG")) {
                emit signingFinished(false, tr("The signature's look couldn't be prepared."), false);
                return;
            }
        }
    }

    setBusy(tr("Signing with your card…"));
    m_signWatcher.setFuture(QtConcurrent::run([request] { return Signer::sign(request); }));
}

bool Backend::signatureBox(const QVariantMap &params, int *page, QRectF *rect, QString *error) const
{
    const QString field = params.value("field").toString();
    if (field.isEmpty()) {
        *page = params.value("page").toInt();
        *rect = params.value("rect").toRectF().normalized();
        if (*page < 0 || *page >= pageCount() || rect->isEmpty()) {
            *error = tr("Drag out the box where the signature goes.");
            return false;
        }
        return true;
    }
    for (const QVariant &value : xfaSignatureFields(-1)) {
        const QVariantMap f = value.toMap();
        if (f.value("name").toString() != field)
            continue;
        const QVariantMap r = f.value("rect").toMap();
        *page = f.value("page").toInt();
        *rect = QRectF(r.value("x").toDouble(), r.value("y").toDouble(), r.value("w").toDouble(), r.value("h").toDouble());
        return true;
    }
    for (const auto &value : PdfOps::fields(m_doc.get())) {
        const QJsonObject f = value.toObject();
        if (f.value("name").toString() != field)
            continue;
        const QJsonObject r = f.value("rect").toObject();
        *page = f.value("page").toInt();
        *rect = QRectF(r.value("x").toDouble(), r.value("y").toDouble(), r.value("w").toDouble(), r.value("h").toDouble());
        return true;
    }
    *error = tr("There is no signature field named %1.").arg(field);
    return false;
}

void Backend::addPlainSignature(const QVariantMap &params)
{
    if (!m_doc || busy() || refuseOnDynamicXfa())
        return;
    const QString look = params.value("look").toString();
    if (look.isEmpty() || look == "standard" || !m_looks.ready(look)) {
        emit errorOccurred(tr("Set up your signature first: type it, draw it, or import a picture of it."));
        return;
    }
    int page = 0;
    QRectF box;
    QString error;
    if (!signatureBox(params, &page, &box, &error)) {
        emit errorOccurred(error);
        return;
    }
    const QSizeF points = pageSize(page);
    const QImage picture = m_looks.plainAppearance(look, QSizeF(box.width() * points.width(), box.height() * points.height()));
    if (apply(PdfOps::addImageStamp(m_doc.get(), page, box, picture, tr("Signature"))))
        emit notice(tr("Signature added. It's a picture of your signature, not a digital one; sign with your card for that."));
}

void Backend::chooseSignatureImage()
{
    m_picker->openImage("signature-image", tr("Choose a picture of your signature"));
}

// ── Creating ────────────────────────────────────────────────────────────

QVariantMap Backend::tools() const
{
    QVariantList papers;
    for (const QString &name : PdfTools::paperNames()) {
        const QSizeF size = PdfTools::paperSize(name);
        papers << QVariantMap{{"name", name}, {"width", size.width()}, {"height", size.height()}};
    }
    return {{"ocr", PdfTools::canRecognizeText()},
            {"ocrLanguages", PdfTools::canRecognizeText() ? PdfTools::recognitionLanguages() : QStringList()},
            {"compressImages", PdfTools::canCompressImages()},
            {"print", !QStandardPaths::findExecutable("lp").isEmpty()},
            {"papers", papers},
            {"defaultPaper", PdfTools::defaultPaper()}};
}

void Backend::adoptCreated(const QString &path, const QString &name)
{
    if (!adopt(path, {}))
        return;
    QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (folder.isEmpty() || !QFileInfo(folder).isDir())
        folder = QDir::homePath();
    m_originalPath = QDir(folder).filePath(name);
    m_untitled = true;
    m_savedIndex = -1; // nothing on disk yet
    emit documentChanged();
    emit historyChanged();
}

void Backend::newBlank(const QString &paper, bool landscape, int pages)
{
    QTemporaryDir dir;
    const QString out = dir.filePath("new.pdf");
    const QSizeF size = PdfTools::paperSize(paper.isEmpty() ? PdfTools::defaultPaper() : paper, landscape);
    const auto result = PdfTools::createBlank(out, size, pages);
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    adoptCreated(out, tr("Untitled.pdf"));
}

void Backend::chooseImagesForNew(const QString &paper)
{
    m_newPaper = paper;
    m_picker->openFiles("new-images", tr("Choose pictures for the new PDF"), "image");
}

void Backend::createFromImages(const QStringList &paths, const QString &paper)
{
    QTemporaryDir dir;
    const QString out = dir.filePath("new.pdf");
    setBusy(tr("Making the PDF…"));
    const auto result = PdfTools::createFromImages(out, paths, paper);
    setBusy({});
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    const QString name = paths.size() == 1 ? QFileInfo(paths.first()).completeBaseName() + ".pdf" : tr("Pictures.pdf");
    adoptCreated(out, name);
}

void Backend::chooseCombine()
{
    m_picker->openFiles("combine", tr("Choose the PDFs to combine, in order"), "pdf");
}

void Backend::combine(const QStringList &paths)
{
    QTemporaryDir dir;
    const QString out = dir.filePath("combined.pdf");
    setBusy(tr("Combining…"));
    const auto result = PdfTools::combine(out, paths);
    setBusy({});
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    adoptCreated(out, tr("Combined.pdf"));
}

// ── Whole-file operations ───────────────────────────────────────────────

bool Backend::refuseRewrite(const QString &what)
{
    if (!m_doc || busy())
        return true;
    if (refuseOnDynamicXfa())
        return true;
    if (hasSignedSignatures()) {
        emit errorOccurred(tr("This document is signed. %1 rewrites the whole file, which would break the signatures; do it before signing.").arg(what));
        return true;
    }
    return false;
}

bool Backend::applyFile(const std::function<PdfOps::Result(const QString &, const QString &)> &operation)
{
    xfaKillFocus();
    const QString out = nextVersionPath();
    const auto result = operation(m_versions[m_index], out);
    if (!result.ok) {
        QFile::remove(out);
        emit errorOccurred(result.error);
        return false;
    }
    return pushVersion(out);
}

void Backend::runInBackground(const QString &busyText, const std::function<PdfOps::Result(const QString &)> &operation,
                              const std::function<void(const PdfOps::Result &)> &done)
{
    const QString out = nextVersionPath();
    auto *watcher = new QFutureWatcher<PdfOps::Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, out, done] {
        watcher->deleteLater();
        const PdfOps::Result result = watcher->result();
        setBusy({});
        if (!result.ok) {
            QFile::remove(out);
            emit errorOccurred(result.error);
        } else if (!pushVersion(out)) {
            return;
        }
        if (done)
            done(result);
    });
    setBusy(busyText);
    watcher->setFuture(QtConcurrent::run([operation, out] { return operation(out); }));
}

void Backend::insertBlankPage(int afterPage)
{
    if (!m_doc || busy() || refuseOnDynamicXfa())
        return;
    const QSizeF size = pageSize(std::clamp(afterPage, 0, pageCount() - 1));
    const QByteArray password = m_password;
    applyFile([&](const QString &in, const QString &out) {
        return PdfTools::insertBlankPage(in, out, afterPage, size, password);
    });
}

void Backend::duplicatePage(int page)
{
    if (!m_doc || busy() || refuseOnDynamicXfa())
        return;
    const QByteArray password = m_password;
    applyFile([&](const QString &in, const QString &out) { return PdfTools::duplicatePage(in, out, page, password); });
}

QString Backend::pageRangeError(const QString &pages) const
{
    QString error;
    if (PdfTools::parsePages(pages, pageCount(), &error).isEmpty())
        return error.isEmpty() ? tr("Give the pages, like 1-3, 5.") : error;
    return {};
}

void Backend::chooseExtract(const QString &pages)
{
    if (!m_doc || refuseOnDynamicXfa())
        return;
    QString error;
    m_extractPages = PdfTools::parsePages(pages, pageCount(), &error);
    if (m_extractPages.isEmpty()) {
        emit errorOccurred(error);
        return;
    }
    const QFileInfo original(m_originalPath);
    const QString first = QString::number(m_extractPages.first() + 1), last = QString::number(m_extractPages.last() + 1);
    const QString range = first == last ? tr("page %1").arg(first) : tr("pages %1-%2").arg(first, last);
    m_picker->savePdf("extract", tr("Save the extracted pages"),
                      original.absolutePath() + "/" + original.completeBaseName() + " (" + range + ").pdf");
}

void Backend::writeExtract(const QString &path)
{
    QString target = path;
    if (!target.endsWith(".pdf", Qt::CaseInsensitive))
        target += ".pdf";
    QTemporaryDir dir;
    const QString temp = dir.filePath("extract.pdf");
    auto result = PdfTools::extractPages(m_versions.value(m_index), temp, m_extractPages, m_password);
    if (result.ok)
        result = PdfOps::atomicCopy(temp, target);
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    emit notice(tr("Saved %n page(s) to %1", nullptr, int(m_extractPages.size())).arg(QFileInfo(target).fileName()));
}

void Backend::chooseSplit(int every)
{
    if (!m_doc || refuseOnDynamicXfa())
        return;
    m_splitEvery = std::max(1, every);
    m_picker->chooseFolder("split", tr("Choose the folder for the split PDFs"));
}

void Backend::writeSplit(const QString &folder)
{
    QStringList written;
    setBusy(tr("Splitting…"));
    const auto result = PdfTools::split(m_versions.value(m_index), folder, QFileInfo(m_originalPath).completeBaseName(),
                                        m_splitEvery, m_password, &written);
    setBusy({});
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    emit notice(tr("Split into %n file(s) in %1", nullptr, int(written.size())).arg(folder));
}

void Backend::addShape(int page, const QString &kind, const QPointF &from, const QPointF &to, const QString &color,
                       double width)
{
    if (m_doc && !refuseOnDynamicXfa())
        apply(PdfOps::addShape(m_doc.get(), page, kind, from, to, color, width));
}

void Backend::addWatermark(const QVariantMap &params)
{
    if (refuseRewrite(tr("A watermark")))
        return;
    PdfTools::Watermark mark;
    mark.text = params.value("text").toString();
    mark.color = params.value("color", mark.color).toString();
    mark.opacity = params.value("opacity", mark.opacity).toDouble();
    mark.fontSize = params.value("fontSize", 0).toDouble();
    mark.angle = params.value("angle", mark.angle).toDouble();
    mark.behind = params.value("behind").toBool();
    mark.offset = QPointF(params.value("offsetX").toDouble(), params.value("offsetY").toDouble());
    QString error;
    const QString pages = params.value("pages").toString();
    mark.pages = pages.trimmed().isEmpty() ? QList<int>() : PdfTools::parsePages(pages, pageCount(), &error);
    if (!error.isEmpty()) {
        emit errorOccurred(error);
        return;
    }
    const QByteArray password = m_password;
    const bool replacing = hasMark("watermark");
    if (applyFile([&](const QString &in, const QString &out) {
            return replaceMark(in, out, password, replacing ? "watermark" : QString(),
                               [&](const QString &from, const QString &to) { return PdfTools::watermark(from, to, mark, password); });
        }) && replacing && !params.value("quiet").toBool())
        emit notice(tr("Watermark updated."));
}

bool Backend::hasMark(const QString &kind) const
{
    for (const QVariant &m : marks())
        if (m.toMap().value("kind").toString() == kind)
            return true;
    return false;
}

// Takes the old mark of a kind off (when there is one) before adding the
// new one, in one step, so Back undoes both.
PdfOps::Result Backend::replaceMark(const QString &in, const QString &out, const QByteArray &password, const QString &kind,
                                    const std::function<PdfOps::Result(const QString &, const QString &)> &add)
{
    if (kind.isEmpty())
        return add(in, out);
    QTemporaryDir dir;
    const QString cleared = dir.filePath("cleared.pdf");
    const auto removed = PdfTools::removeMarks(in, cleared, password, kind);
    if (!removed.ok)
        return removed;
    return add(cleared, out);
}

QVariantList Backend::marks() const
{
    QVariantList list;
    if (!m_doc || dynamicXfa() || m_index < 0)
        return list;
    for (const auto &m : PdfTools::marks(m_versions.value(m_index), m_password))
        list << QVariantMap{{"kind", m.kind}, {"settings", m.settings.toVariantMap()}, {"pages", m.pages}};
    return list;
}

void Backend::removeMarks(const QString &kind)
{
    if (refuseRewrite(tr("Removing it")))
        return;
    const QByteArray password = m_password;
    int removed = 0;
    if (applyFile([&](const QString &in, const QString &out) { return PdfTools::removeMarks(in, out, password, kind, &removed); }))
        emit notice(kind == "watermark"  ? tr("Watermark removed from %n page(s).", nullptr, removed)
                    : kind == "bates"    ? tr("Bates numbers removed from %n page(s).", nullptr, removed)
                                         : tr("Header and footer removed from %n page(s).", nullptr, removed));
}

static PdfTools::HeaderFooter headerFooterFrom(const QVariantMap &params)
{
    PdfTools::HeaderFooter spec;
    spec.topLeft = params.value("topLeft").toString();
    spec.topCenter = params.value("topCenter").toString();
    spec.topRight = params.value("topRight").toString();
    spec.bottomLeft = params.value("bottomLeft").toString();
    spec.bottomCenter = params.value("bottomCenter").toString();
    spec.bottomRight = params.value("bottomRight").toString();
    spec.fontSize = params.value("fontSize", spec.fontSize).toDouble();
    spec.color = params.value("color", spec.color).toString();
    spec.margin = params.value("margin", spec.margin).toDouble();
    spec.startNumber = params.value("startNumber", spec.startNumber).toInt();
    spec.batesPrefix = params.value("batesPrefix").toString();
    spec.batesSuffix = params.value("batesSuffix").toString();
    spec.batesStart = params.value("batesStart", spec.batesStart).toInt();
    spec.batesDigits = params.value("batesDigits", spec.batesDigits).toInt();
    return spec;
}

QString Backend::previewSlot(const QVariantMap &params, const QString &slot) const
{
    PdfTools::HeaderFooter spec = headerFooterFrom(params);
    spec.fileName = QFileInfo(m_originalPath).fileName();
    return PdfTools::expandSlot(slot, spec, 0, 0, pageCount());
}

void Backend::addHeaderFooter(const QVariantMap &params)
{
    if (refuseRewrite(tr("A header or footer")))
        return;
    PdfTools::HeaderFooter spec = headerFooterFrom(params);
    spec.fileName = QFileInfo(m_originalPath).fileName();
    spec.kind = params.value("kind").toString() == "bates" ? "bates" : "headerFooter";
    QString error;
    const QString pages = params.value("pages").toString();
    spec.pages = pages.trimmed().isEmpty() ? QList<int>() : PdfTools::parsePages(pages, pageCount(), &error);
    if (!error.isEmpty()) {
        emit errorOccurred(error);
        return;
    }
    const QByteArray password = m_password;
    const bool replacing = hasMark(spec.kind);
    if (applyFile([&](const QString &in, const QString &out) {
            return replaceMark(in, out, password, replacing ? spec.kind : QString(),
                               [&](const QString &from, const QString &to) { return PdfTools::headerFooter(from, to, spec, password); });
        }) && replacing)
        emit notice(spec.kind == "bates" ? tr("Bates numbers updated.") : tr("Header and footer updated."));
}

void Backend::flatten()
{
    if (refuseRewrite(tr("Flattening")))
        return;
    const QByteArray password = m_password;
    if (applyFile([&](const QString &in, const QString &out) { return PdfTools::flatten(in, out, password); }))
        emit notice(tr("Flattened: comments and filled fields are now part of the pages."));
}

void Backend::recognizeText(const QString &language)
{
    if (refuseRewrite(tr("Recognizing text")))
        return;
    xfaKillFocus();
    const QString in = m_versions[m_index];
    const QByteArray password = m_password;
    QPointer<Backend> self(this);
    auto recognized = std::make_shared<int>(0);
    runInBackground(
        tr("Recognizing text…"),
        [=](const QString &out) {
            return PdfTools::recognizeText(
                in, out, password, language,
                [self](int done, int total) {
                    QMetaObject::invokeMethod(self, [self, done, total] {
                        if (self && self->busy())
                            self->setBusy(tr("Recognizing text: page %1 of %2…").arg(done + 1 > total ? total : done + 1).arg(total));
                    });
                },
                recognized.get());
        },
        [this, recognized](const PdfOps::Result &result) {
            if (result.ok)
                emit notice(tr("Recognized the text of %n page(s). It can be searched, selected, and copied now.", nullptr, *recognized));
        });
}

void Backend::compress(bool images)
{
    if (refuseRewrite(tr("Reducing the size")))
        return;
    xfaKillFocus();
    const QString in = m_versions[m_index];
    const QByteArray password = m_password;
    const qint64 before = QFileInfo(in).size();
    runInBackground(
        tr("Reducing the file size…"), [=](const QString &out) { return PdfTools::compress(in, out, password, images); },
        [this, before](const PdfOps::Result &result) {
            if (!result.ok)
                return;
            const qint64 after = QFileInfo(m_versions[m_index]).size();
            const QLocale locale;
            if (after >= before)
                emit notice(tr("This PDF is already as small as YuzuPDF can make it (%1).").arg(locale.formattedDataSize(before)));
            else
                emit notice(tr("Reduced from %1 to %2.").arg(locale.formattedDataSize(before), locale.formattedDataSize(after)));
        });
}

void Backend::protect(const QVariantMap &params)
{
    if (refuseRewrite(tr("Protecting")))
        return;
    PdfTools::Protection protection;
    protection.openPassword = params.value("openPassword").toString().toUtf8();
    protection.permissionsPassword = params.value("permissionsPassword").toString().toUtf8();
    protection.print = params.value("print", true).toBool();
    protection.copy = params.value("copy", true).toBool();
    protection.edit = params.value("edit", true).toBool();
    protection.annotate = params.value("annotate", true).toBool();
    xfaKillFocus();
    const QString out = nextVersionPath();
    const auto result = PdfTools::protect(m_versions[m_index], out, protection, m_password);
    if (!result.ok) {
        QFile::remove(out);
        emit errorOccurred(result.error);
        return;
    }
    // From here on the document opens with its new password; going back
    // goes back to the old one.
    const QByteArray next = protection.openPassword;
    if (pushVersion(out, &next))
        emit notice(protection.openPassword.isEmpty()
                        ? tr("Restrictions set. Save to keep them.")
                        : tr("Password set. Save to keep it; the saved PDF asks for it when it opens."));
}

void Backend::unprotect()
{
    if (refuseRewrite(tr("Removing the password")))
        return;
    if (!m_doc->isEncrypted()) {
        emit notice(tr("This PDF has no password or restrictions."));
        return;
    }
    xfaKillFocus();
    const QString out = nextVersionPath();
    const auto result = PdfTools::unprotect(m_versions[m_index], out, m_password);
    if (!result.ok) {
        QFile::remove(out);
        emit errorOccurred(result.error);
        return;
    }
    const QByteArray none;
    if (pushVersion(out, &none))
        emit notice(tr("Password and restrictions removed. Save to keep the change."));
}

QVariantMap Backend::properties() const
{
    if (!m_doc)
        return {};
    QVariantMap map = PdfTools::properties(m_doc.get(), m_versions.value(m_index)).toVariantMap();
    map["file"] = m_originalPath;
    map["xfa"] = xfaKind();
    map["signed"] = hasSignedSignatures();
    return map;
}

void Backend::setProperties(const QVariantMap &values)
{
    if (!m_doc || busy() || refuseOnDynamicXfa())
        return;
    QJsonObject changed;
    const QVariantMap now = properties();
    for (const char *key : {"title", "author", "subject", "keywords"})
        if (values.contains(key) && values.value(key).toString() != now.value(key).toString())
            changed[key] = values.value(key).toString();
    if (changed.isEmpty())
        return;
    apply(PdfTools::setProperties(m_doc.get(), changed));
}

void Backend::chooseExportText()
{
    if (!m_doc || refuseOnDynamicXfa())
        return;
    const QFileInfo original(m_originalPath);
    m_picker->saveFile("export-text", tr("Export the text"), original.absolutePath() + "/" + original.completeBaseName() + ".txt",
                       tr("Text files"), {"*.txt"});
}

void Backend::writeText(const QString &path)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        emit errorOccurred(tr("%1 can't be written: %2").arg(path, file.errorString()));
        return;
    }
    const QString text = PdfTools::text(m_doc.get());
    file.write(text.toUtf8());
    if (!file.commit()) {
        emit errorOccurred(tr("%1 can't be written: %2").arg(path, file.errorString()));
        return;
    }
    if (text.trimmed().remove('\f').trimmed().isEmpty())
        emit notice(tr("Saved %1, but this PDF has no text; recognize its text first (Edit, then Recognize text).").arg(QFileInfo(path).fileName()));
    else
        emit notice(tr("Saved %1").arg(QFileInfo(path).fileName()));
}

void Backend::chooseExportImages(int dpi)
{
    if (!m_doc || refuseOnDynamicXfa())
        return;
    m_exportDpi = dpi;
    m_picker->chooseFolder("export-images", tr("Choose the folder for the page pictures"));
}

void Backend::writeImages(const QString &folder)
{
    QStringList written;
    setBusy(tr("Saving the pages as pictures…"));
    const auto result = PdfTools::exportImages(m_doc.get(), folder, QFileInfo(m_originalPath).completeBaseName(),
                                               m_exportDpi, {}, &written);
    setBusy({});
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    emit notice(tr("Saved %n picture(s) in %1", nullptr, int(written.size())).arg(folder));
}

QVariantList Backend::printers() const
{
    QVariantList list;
    for (const auto &p : PdfTools::printers())
        list << QVariantMap{{"name", p.name}, {"default", p.isDefault}};
    return list;
}

void Backend::print(const QVariantMap &params)
{
    if (!m_doc || busy())
        return;
    xfaKillFocus();
    const QString pages = params.value("pages").toString();
    if (!pages.trimmed().isEmpty() && pages.trimmed().toLower() != "all") {
        const QString error = pageRangeError(pages);
        if (!error.isEmpty()) {
            emit errorOccurred(error);
            return;
        }
    }
    // The printing system can't open a password-protected file, so it gets
    // an unlocked copy, kept only until the job is queued.
    QString path = m_versions[m_index];
    QTemporaryDir dir;
    if (m_doc->isEncrypted()) {
        const QString open = dir.filePath("print.pdf");
        const auto result = PdfTools::unprotect(path, open, m_password);
        if (!result.ok) {
            emit errorOccurred(result.error);
            return;
        }
        path = open;
    }
    // A dynamic XFA form prints as PDFium lays it out.
    if (dynamicXfa() && m_engine) {
        QString error;
        const QString laidOut = dir.filePath("form.pdf");
        if (m_engine->save(laidOut, false, &error))
            path = laidOut;
    }
    setBusy(tr("Sending to the printer…"));
    const auto result = PdfTools::print(path, params.value("printer").toString(), params.value("copies", 1).toInt(), pages,
                                        params.value("twoSided").toBool());
    setBusy({});
    if (!result.ok) {
        emit errorOccurred(result.error);
        return;
    }
    emit notice(tr("Sent to %1.").arg(params.value("printer").toString().isEmpty() ? tr("the printer") : params.value("printer").toString()));
}

// ── Clearing signatures ─────────────────────────────────────────────────

void Backend::clearSignature(const QString &field, bool removeField)
{
    if (!m_doc || busy() || field.isEmpty())
        return;
    const QByteArray password = m_password;
    int cleared = 0;
    if (!applyFile([&](const QString &in, const QString &out) {
            return clearSignatures(in, out, password, {field}, removeField, &cleared);
        }))
        return;
    m_signedHere = false;
    emit notice(removeField ? tr("Signature field removed. Save to keep the change.")
                            : tr("Signature cleared; the field can be signed again. Save to keep the change."));
}

void Backend::clearAllSignatures(bool removeFields)
{
    if (!m_doc || busy())
        return;
    const QByteArray password = m_password;
    int cleared = 0;
    if (!applyFile([&](const QString &in, const QString &out) {
            return clearSignatures(in, out, password, {}, removeFields, &cleared);
        }))
        return;
    m_signedHere = false;
    emit notice(tr("Cleared %n signature(s). Save to keep the change.", nullptr, cleared));
}
