#pragma once

// How a signature looks: "standard" (the signer's name and details, drawn
// by Poppler), "typed" (a name in a script font), "drawn" (made with the
// pointer), or "image" (an imported picture of a signature). The typed name,
// the drawing, and the picture are kept in ~/.local/share/yuzupdf/signature
// (only the user can read it), so they're made once.

#include <QImage>
#include <QObject>
#include <QQuickImageProvider>
#include <QSizeF>
#include <QStringList>
#include <QVariantList>

class SignatureLooks : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString typedName READ typedName NOTIFY changed)
    Q_PROPERTY(QString typedFont READ typedFont NOTIFY changed)
    Q_PROPERTY(QString inkColor READ inkColor NOTIFY changed)
    Q_PROPERTY(bool hasDrawn READ hasDrawn NOTIFY changed)
    Q_PROPERTY(bool hasImage READ hasImage NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QStringList fonts READ fonts CONSTANT)

public:
    explicit SignatureLooks(QObject *parent = nullptr);

    static QString directory();
    // Registers the bundled script fonts; call once QGuiApplication exists.
    static void registerFonts();
    static QStringList fonts();

    QString typedName() const { return m_typedName; }
    QString typedFont() const { return m_typedFont; }
    QString inkColor() const { return m_inkColor; }
    bool hasDrawn() const;
    bool hasImage() const;
    int revision() const { return m_revision; }

    // True when `look` can be drawn now (standard always can).
    Q_INVOKABLE bool ready(const QString &look) const;

    Q_INVOKABLE void setTyped(const QString &name, const QString &font, const QString &color);
    // Strokes in the pad's own coordinates (lists of points), padded and
    // cropped to what was drawn.
    Q_INVOKABLE bool saveDrawing(const QVariantList &strokes, double width, const QString &color);
    // Keeps a copy of the picture; a near-white background (a scanned
    // signature) becomes transparent when asked.
    Q_INVOKABLE bool importImage(const QString &pathOrUrl, bool clearWhite);
    Q_INVOKABLE void forget(const QString &look);

    // The signature itself on a transparent background, cropped tight.
    QImage graphic(const QString &look) const;
    // A plain signature: the graphic fitted to a box of `size` points.
    QImage plainAppearance(const QString &look, const QSizeF &size) const;
    // A card signature: the graphic on the left, the details on the right,
    // the way Acrobat lays out a custom appearance.
    QImage cardAppearance(const QString &look, const QSizeF &size, const QString &details) const;

    static QImage trimmed(const QImage &image);
    static QImage clearedWhite(const QImage &image);

signals:
    void changed();
    void errorOccurred(const QString &message);

private:
    void load();
    void save();
    void bump();

    QString m_typedName;
    QString m_typedFont = "Dancing Script";
    QString m_inkColor = "#1F3A93";
    int m_revision = 0;
};

// image://signature/<look>/<revision>: the look's graphic, for previews.
// The revision is only there so QML asks again after a change.
class SignatureImageProvider : public QQuickImageProvider {
public:
    explicit SignatureImageProvider(SignatureLooks *looks) : QQuickImageProvider(QQuickImageProvider::Image), m_looks(looks) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    SignatureLooks *m_looks;
};
