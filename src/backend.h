#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariantList>
#include <memory>

#include "pdfops.h"
#include "signaturelooks.h"
#include "signer.h"

class FilePicker;
class XfaEngine;
class PageRenderer;
namespace Poppler {
class Document;
}

// The open document and everything done to it. Every edit produces a new
// version file in a private working directory, so the original is never
// touched, undo and redo are just moving between versions, and saving is an
// exact byte copy (which signatures depend on).
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY documentChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY documentChanged)
    Q_PROPERTY(QString filePath READ filePath NOTIFY documentChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY pageCountChanged)
    Q_PROPERTY(int generation READ generation NOTIFY documentChanged)
    Q_PROPERTY(QString pdfVersion READ pdfVersion NOTIFY documentChanged)
    Q_PROPERTY(bool xfa READ xfa NOTIFY documentChanged)
    Q_PROPERTY(QString xfaKind READ xfaKind NOTIFY documentChanged)
    Q_PROPERTY(int xfaRevision READ xfaRevision NOTIFY xfaRevisionChanged)
    Q_PROPERTY(bool xfaFocused READ xfaFocused NOTIFY xfaFocusChanged)
    Q_PROPERTY(int xfaCursor READ xfaCursor NOTIFY xfaCursorChanged)
    Q_PROPERTY(bool encrypted READ encrypted NOTIFY documentChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY historyChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString busyText READ busyText NOTIFY busyChanged)
    Q_PROPERTY(QVariantList signatures READ signatures NOTIFY signaturesChanged)
    Q_PROPERTY(bool hasSignedSignatures READ hasSignedSignatures NOTIFY signaturesChanged)
    Q_PROPERTY(QVariantList certificates READ certificates NOTIFY cardChanged)
    Q_PROPERTY(int preferredCertificate READ preferredCertificate NOTIFY cardChanged)
    Q_PROPERTY(QString cardState READ cardState NOTIFY cardChanged)
    Q_PROPERTY(QString cardReader READ cardReader NOTIFY cardChanged)
    Q_PROPERTY(bool cardChecking READ cardChecking NOTIFY cardChanged)
    Q_PROPERTY(QString signerName READ signerName NOTIFY cardChanged)
    Q_PROPERTY(SignatureLooks *looks READ looks CONSTANT)

public:
    explicit Backend(FilePicker *picker, PageRenderer *renderer, QObject *parent = nullptr);
    ~Backend() override;

    bool loaded() const { return bool(m_doc); }
    QString fileName() const;
    QString filePath() const { return m_originalPath; }
    int pageCount() const;
    int generation() const { return m_generation; }
    QString pdfVersion() const;
    bool xfa() const;
    QString xfaKind() const;
    bool dynamicXfa() const;
    int xfaRevision() const { return m_xfaRevision; }
    bool xfaFocused() const;
    int xfaCursor() const { return m_xfaCursor; }
    QImage renderXfa(int page, int width);
    bool encrypted() const;
    bool canUndo() const { return m_index > 0; }
    bool canRedo() const { return m_index + 1 < m_versions.size(); }
    bool dirty() const { return m_doc && m_index != m_savedIndex; }
    bool busy() const { return !m_busyText.isEmpty(); }
    QString busyText() const { return m_busyText; }
    QVariantList signatures() const { return m_signatures; }
    bool hasSignedSignatures() const;
    QVariantList certificates() const;
    int preferredCertificate() const { return m_preferred; }
    QString cardState() const { return m_card.state; }
    QString cardReader() const { return m_card.reader; }
    bool cardChecking() const { return m_cardWatcher.isRunning(); }
    QString signerName() const;
    SignatureLooks *looks() { return &m_looks; }
    QString currentVersionPath() const { return m_versions.value(m_index); }

    Q_INVOKABLE void open(const QString &pathOrUrl);
    Q_INVOKABLE void chooseFile();
    Q_INVOKABLE void unlock(const QString &password);
    Q_INVOKABLE void save();
    Q_INVOKABLE void saveAs();
    Q_INVOKABLE void close();

    Q_INVOKABLE QSizeF pageSize(int page) const;
    Q_INVOKABLE QVariantList fields(int page) const;
    Q_INVOKABLE QVariantList annotations(int page) const;

    Q_INVOKABLE void setFieldText(int page, int id, const QString &text);
    Q_INVOKABLE void setFieldChecked(int page, int id, bool checked);
    Q_INVOKABLE void setFieldChoice(int page, int id, int index);

    // Colors are "#rrggbb"; the tool options in the window pick them.
    Q_INVOKABLE void addHighlight(int page, const QRectF &rect, const QString &color, const QString &kind);
    Q_INVOKABLE void addNote(int page, const QPointF &at, const QString &text, const QString &color);
    Q_INVOKABLE void addFreeText(int page, const QRectF &rect, const QString &text, const QString &color, double fontSize);
    Q_INVOKABLE void addInk(int page, const QVariantList &strokes, const QString &color, double width);
    // Checks every signature again (after installing a root certificate, say).
    Q_INVOKABLE void verifySignatures();
    Q_INVOKABLE void removeAnnotation(int page, int index);

    Q_INVOKABLE void deletePage(int page);
    Q_INVOKABLE void rotatePage(int page, int degrees);
    Q_INVOKABLE void movePage(int from, int to);
    Q_INVOKABLE void chooseInsert(int afterPage);
    Q_INVOKABLE void insertFile(const QString &path, int afterPage);

    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

    Q_INVOKABLE QVariantList search(const QString &text) const;

    // Pointer and keyboard input for a dynamic XFA form, in points from
    // the page's top left. kind: press, release, move, double.
    Q_INVOKABLE void xfaMouse(int page, const QString &kind, double x, double y, int button, int modifiers);
    Q_INVOKABLE bool xfaKey(int page, int key, const QString &text, int modifiers);
    Q_INVOKABLE void xfaKillFocus();

    Q_INVOKABLE void refreshCard();
    // params: certificate (index), pin, reason, location, look (standard,
    // typed, drawn, image), and either field (a signature field's name) or
    // page and rect (normalized).
    Q_INVOKABLE void sign(const QVariantMap &params);
    // A plain signature: the look as a picture on the page, no card. params:
    // look, and field or page and rect, as for sign.
    Q_INVOKABLE void addPlainSignature(const QVariantMap &params);
    // Opens the file dialog for a signature picture; signatureImagePicked
    // answers.
    Q_INVOKABLE void chooseSignatureImage();


signals:
    void documentChanged();
    void pageCountChanged();
    void historyChanged();
    void busyChanged();
    void signaturesChanged();
    void cardChanged();
    void errorOccurred(const QString &message);
    void notice(const QString &message);
    void passwordRequested(bool retry);
    void signingFinished(bool ok, const QString &message, bool badPin);
    void signatureImagePicked(const QString &path);
    void saved(const QString &path);
    void saveCancelled();
    void xfaRevisionChanged();
    void xfaFocusChanged();
    void xfaCursorChanged();

private:
    bool apply(const PdfOps::Result &result);
    bool commit();
    bool pushVersion(const QString &path);
    bool reload();
    QString nextVersionPath();
    void setBusy(const QString &text);
    void refreshSignatures();
    // A dynamic form's own signature fields as laid out (all pages for
    // -1), in the shape fields() gives, signed when the AcroForm field
    // Acrobat signs each into is.
    QVariantList xfaSignatureFields(int page) const;
    void warnIfSigned();
    void writeTo(const QString &path);
    bool openEngine(const QString &path);
    void commitEngine();
    bool refuseOnDynamicXfa();
    // Where a signature goes: a field's page and box, or the given ones.
    bool signatureBox(const QVariantMap &params, int *page, QRectF *rect, QString *error) const;

    FilePicker *m_picker;
    PageRenderer *m_renderer;
    std::unique_ptr<QTemporaryDir> m_work;
    std::unique_ptr<Poppler::Document> m_doc;
    QString m_originalPath, m_pendingPath, m_savePath;
    QByteArray m_password;
    QStringList m_versions;
    int m_index = -1;
    int m_savedIndex = 0;
    int m_versionCounter = 0;
    int m_generation = 0;
    int m_lastPageCount = 0;
    int m_insertAfter = -1;
    bool m_signedHere = false;
    int m_xfaKind = 0; // Xfa::Kind of the open document
    std::unique_ptr<XfaEngine> m_engine; // for dynamic XFA
    QString m_enginePath;                // the version file the engine has open
    QByteArray m_engineBaseline;         // the XFA data as PDFium writes it for that version
    int m_xfaRevision = 0;
    int m_xfaCursor = Qt::ArrowCursor;
    QString m_busyText;
    QVariantList m_signatures;
    QHash<QString, QImage> m_appearances; // signed dynamic-form fields, by version, name, and size
    QFutureWatcher<QVariantList> m_signatureWatcher;
    QFutureWatcher<QPair<Signer::CardStatus, QList<Signer::Certificate>>> m_cardWatcher;
    QFutureWatcher<PdfOps::Result> m_signWatcher;
    QString m_signOutput;
    Signer::CardStatus m_card;
    QList<Signer::Certificate> m_certificates;
    int m_preferred = -1;
    SignatureLooks m_looks;
};
