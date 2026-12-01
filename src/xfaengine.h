#pragma once

// Dynamic XFA forms, through PDFium's XFA engine (bundled; see
// deps/pdfium.json). A dynamic form has no real PDF pages: PDFium lays them
// out from the XFA template, runs the form's scripts, takes clicks and
// typing, and on save writes the values into the XFA data where Acrobat
// reads them. Every call happens on the GUI thread; PDFium isn't
// thread-safe.

#include <QHash>
#include <QImage>
#include <QList>
#include <QObject>
#include <QRectF>
#include <QSizeF>
#include <QTimer>
#include <memory>

struct FPDF_FORMFILLINFO_;

class XfaEngine : public QObject {
    Q_OBJECT

public:
    explicit XfaEngine(QObject *parent = nullptr);
    ~XfaEngine() override;

    // False with *error set when the file can't be opened or its XFA won't load.
    bool open(const QString &path, const QByteArray &password, QString *error);
    void close();
    bool isOpen() const;

    int pageCount() const;
    QSizeF pageSize(int page) const; // points
    QImage render(int page, int width);

    // Pointer input in points from the page's top left corner. `buttons`
    // and `modifiers` are Qt values.
    void mousePress(int page, double x, double y, Qt::MouseButton button, Qt::KeyboardModifiers modifiers);
    void mouseRelease(int page, double x, double y, Qt::MouseButton button, Qt::KeyboardModifiers modifiers);
    void mouseMove(int page, double x, double y, Qt::KeyboardModifiers modifiers);
    void mouseDoubleClick(int page, double x, double y, Qt::KeyboardModifiers modifiers);
    void wheel(int page, double x, double y, int dx, int dy);
    // A Qt key, and the text it produced.
    bool key(int page, int qtKey, const QString &text, Qt::KeyboardModifiers modifiers);
    void killFocus();
    bool hasFocus() const;
    int fieldTypeAt(int page, double x, double y) const;

    // The form's signature fields as laid out: each one's SOM name (as
    // Xfa::signatureFields gives it), page, and the box the signature goes
    // in (the field less its caption and margins) in points from the
    // page's top left. PDFium doesn't say where it put a field, so the boxes
    // are found by asking what lies at each point, and matched to the
    // template's signature fields in order and by size; a box that matches
    // none is left out.
    struct SignatureField {
        QString name;
        int page = 0;
        QRectF rect;
    };
    QList<SignatureField> signatureFields();
    // The same for a file, laid out by an engine of its own.
    static QList<SignatureField> signatureFields(const QString &path, const QByteArray &password);

    // Writes the document, form data included. Incremental keeps existing
    // signatures valid.
    bool save(const QString &path, bool incremental, QString *error);

    static QString version();
    // Writes `in` to `out` with an appearance stream on every annotation
    // that lacks one (Poppler doesn't store the ones it draws), so that
    // flattening has something to put on the page.
    static bool generateAppearances(const QString &in, const QString &out, const QByteArray &password, QString *error);

signals:
    void invalidated(int page);
    void changed();             // the form's data changed (a field was committed)
    void alert(const QString &title, const QString &message);
    void cursorChanged(int shape); // Qt::CursorShape
    void focusChanged(bool focused);

private:
    struct Private;
    std::unique_ptr<Private> d;
};
