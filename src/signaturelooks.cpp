#include "signaturelooks.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

namespace {

constexpr int kPixelsPerPoint = 4; // sharp when printed and zoomed in

QString typedPath() { return SignatureLooks::directory() + "/typed.json"; }
QString drawnPath() { return SignatureLooks::directory() + "/drawn.png"; }
QString imagePath() { return SignatureLooks::directory() + "/image.png"; }

bool writeImage(const QImage &image, const QString &path)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && file.commit();
}

// Draws `image` as large as fits in `box`, centered.
void drawFitted(QPainter &painter, const QImage &image, const QRectF &box)
{
    if (image.isNull() || box.isEmpty())
        return;
    const QSizeF size = QSizeF(image.size()).scaled(box.size(), Qt::KeepAspectRatio);
    const QRectF target(box.center() - QPointF(size.width() / 2, size.height() / 2), size);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(target, image);
}

} // namespace

SignatureLooks::SignatureLooks(QObject *parent) : QObject(parent)
{
    load();
}

QString SignatureLooks::directory()
{
    const QString overridden = qEnvironmentVariable("YUZUPDF_DATA_DIR");
    const QString base = overridden.isEmpty()
                             ? QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/yuzupdf"
                             : overridden;
    return base + "/signature";
}

void SignatureLooks::registerFonts()
{
    for (const char *file : {":/fonts/DancingScript.ttf", ":/fonts/GreatVibes.ttf", ":/fonts/Caveat.ttf"})
        QFontDatabase::addApplicationFont(QString::fromLatin1(file));
}

QStringList SignatureLooks::fonts()
{
    return {"Dancing Script", "Great Vibes", "Caveat"};
}

bool SignatureLooks::hasDrawn() const
{
    return QFileInfo::exists(drawnPath());
}

bool SignatureLooks::hasImage() const
{
    return QFileInfo::exists(imagePath());
}

bool SignatureLooks::ready(const QString &look) const
{
    if (look == "typed")
        return !m_typedName.trimmed().isEmpty();
    if (look == "drawn")
        return hasDrawn();
    if (look == "image")
        return hasImage();
    return true;
}

void SignatureLooks::load()
{
    QFile file(typedPath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    m_typedName = o.value("name").toString();
    m_typedFont = o.value("font").toString(m_typedFont);
    m_inkColor = o.value("color").toString(m_inkColor);
}

void SignatureLooks::save()
{
    // A signature is personal; keep the folder to its owner.
    QDir().mkpath(directory());
    QFile::setPermissions(directory(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QSaveFile file(typedPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{"name", m_typedName}, {"font", m_typedFont}, {"color", m_inkColor}}).toJson());
        file.commit();
    }
}

void SignatureLooks::bump()
{
    ++m_revision;
    emit changed();
}

void SignatureLooks::setTyped(const QString &name, const QString &font, const QString &color)
{
    m_typedName = name.trimmed();
    if (!font.isEmpty())
        m_typedFont = font;
    if (!color.isEmpty())
        m_inkColor = color;
    save();
    bump();
}

bool SignatureLooks::saveDrawing(const QVariantList &strokes, double width, const QString &color)
{
    QRectF bounds;
    QList<QPolygonF> lines;
    for (const QVariant &stroke : strokes) {
        QPolygonF line;
        for (const QVariant &point : stroke.toList())
            line << point.toPointF();
        if (line.size() < 2)
            continue;
        bounds = bounds.isNull() ? line.boundingRect() : bounds.united(line.boundingRect());
        lines << line;
    }
    if (lines.isEmpty()) {
        emit errorOccurred(tr("Draw your signature first."));
        return false;
    }
    // Drawn at 4x the pad's size so it stays smooth when scaled up.
    const double scale = 4, pad = width * 2;
    const QRectF area = bounds.adjusted(-pad, -pad, pad, pad);
    QImage image((area.size() * scale).toSize().expandedTo(QSize(8, 8)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(scale, scale);
    painter.translate(-area.topLeft());
    painter.setPen(QPen(QColor(color), width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const QPolygonF &line : lines) {
        QPainterPath path(line.first());
        // Smooth the pointer's corners with midpoints as control points.
        for (int i = 1; i + 1 < line.size(); ++i)
            path.quadTo(line[i], (line[i] + line[i + 1]) / 2);
        path.lineTo(line.last());
        painter.drawPath(path);
    }
    painter.end();
    QDir().mkpath(directory());
    QFile::setPermissions(directory(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    if (!writeImage(image, drawnPath())) {
        emit errorOccurred(tr("The drawing couldn't be saved in %1.").arg(directory()));
        return false;
    }
    m_inkColor = color;
    save();
    bump();
    return true;
}

bool SignatureLooks::importImage(const QString &pathOrUrl, bool clearWhite)
{
    const QUrl url(pathOrUrl);
    const QString path = url.isLocalFile() ? url.toLocalFile() : pathOrUrl;
    QImage image(path);
    if (image.isNull()) {
        emit errorOccurred(tr("%1 isn't a picture YuzuPDF can read (PNG or JPEG work).").arg(QFileInfo(path).fileName()));
        return false;
    }
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (clearWhite)
        image = clearedWhite(image);
    image = trimmed(image);
    // Big photos are scaled down; a signature doesn't need 12 megapixels.
    if (image.width() > 2400)
        image = image.scaledToWidth(2400, Qt::SmoothTransformation);
    QDir().mkpath(directory());
    QFile::setPermissions(directory(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    if (!writeImage(image, imagePath())) {
        emit errorOccurred(tr("The picture couldn't be saved in %1.").arg(directory()));
        return false;
    }
    bump();
    return true;
}

void SignatureLooks::forget(const QString &look)
{
    if (look == "drawn")
        QFile::remove(drawnPath());
    else if (look == "image")
        QFile::remove(imagePath());
    else if (look == "typed") {
        m_typedName.clear();
        save();
    }
    bump();
}

QImage SignatureLooks::clearedWhite(const QImage &source)
{
    // Paper is near white; ink is darker. Fade the alpha with lightness so
    // anti-aliased edges stay soft.
    QImage image = source.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = line[x];
            const int light = qMin(qRed(p), qMin(qGreen(p), qBlue(p)));
            int alpha = qAlpha(p);
            if (light >= 235)
                alpha = 0;
            else if (light > 180)
                alpha = alpha * (235 - light) / 55;
            line[x] = qRgba(qRed(p), qGreen(p), qBlue(p), alpha);
        }
    }
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

QImage SignatureLooks::trimmed(const QImage &source)
{
    const QImage image = source.convertToFormat(QImage::Format_ARGB32);
    int left = image.width(), right = -1, top = image.height(), bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(line[x]) > 8) {
                left = qMin(left, x);
                right = qMax(right, x);
                top = qMin(top, y);
                bottom = qMax(bottom, y);
            }
        }
    }
    if (right < left || bottom < top)
        return source;
    return source.copy(QRect(QPoint(left, top), QPoint(right, bottom)));
}

QImage SignatureLooks::graphic(const QString &look) const
{
    if (look == "drawn")
        return QImage(drawnPath());
    if (look == "image")
        return QImage(imagePath());
    if (look == "typed" && !m_typedName.trimmed().isEmpty()) {
        QFont font(m_typedFont);
        font.setPixelSize(160);
        const QFontMetricsF metrics(font);
        const QRectF bounds = metrics.boundingRect(m_typedName);
        QImage image((bounds.size() + QSizeF(80, 60)).toSize(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.setFont(font);
        painter.setPen(QColor(m_inkColor));
        painter.drawText(QPointF(40 - bounds.left(), 30 - bounds.top()), m_typedName);
        painter.end();
        return trimmed(image);
    }
    return {};
}

QImage SignatureLooks::plainAppearance(const QString &look, const QSizeF &size) const
{
    QImage image((size * kPixelsPerPoint).toSize().expandedTo(QSize(8, 8)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    drawFitted(painter, graphic(look), QRectF(QPointF(), image.size()).adjusted(image.width() * 0.03, image.height() * 0.06,
                                                                               -image.width() * 0.03, -image.height() * 0.06));
    painter.end();
    return image;
}

QImage SignatureLooks::cardAppearance(const QString &look, const QSizeF &size, const QString &details) const
{
    QImage image((size * kPixelsPerPoint).toSize().expandedTo(QSize(8, 8)), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const QRectF all(QPointF(), image.size());
    const double gap = all.width() * 0.03;
    // Wide boxes put the signature beside the details, tall ones above.
    const bool beside = all.width() >= all.height() * 1.6;
    const QRectF art = beside ? QRectF(all.left() + gap, all.top() + gap, all.width() * 0.5 - 1.5 * gap, all.height() - 2 * gap)
                              : QRectF(all.left() + gap, all.top() + gap, all.width() - 2 * gap, all.height() * 0.58 - 1.5 * gap);
    const QRectF text = beside ? QRectF(all.left() + all.width() * 0.5 + gap / 2, all.top() + gap, all.width() * 0.5 - 1.5 * gap, all.height() - 2 * gap)
                               : QRectF(all.left() + gap, all.top() + all.height() * 0.58, all.width() - 2 * gap, all.height() * 0.42 - gap);
    drawFitted(painter, graphic(look), art);

    // The details as large as fit their half.
    const QStringList lines = details.split('\n');
    QFont font("Sans");
    int pixel = int(text.height() / qMax(1, int(lines.size())) / 1.25);
    for (; pixel > 6; --pixel) {
        font.setPixelSize(pixel);
        const QFontMetricsF m(font);
        double widest = 0;
        for (const QString &line : lines)
            widest = qMax(widest, m.horizontalAdvance(line));
        if (widest <= text.width() && m.lineSpacing() * lines.size() <= text.height())
            break;
    }
    font.setPixelSize(qMax(6, pixel));
    painter.setFont(font);
    painter.setPen(QColor("#1b1b1f"));
    const QFontMetricsF m(font);
    double y = text.top() + (text.height() - m.lineSpacing() * lines.size()) / 2 + m.ascent();
    for (const QString &line : lines) {
        painter.drawText(QPointF(text.left(), y), line);
        y += m.lineSpacing();
    }
    painter.end();
    return image;
}

QImage SignatureImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    QImage image = m_looks->graphic(id.section('/', 0, 0));
    if (image.isNull()) {
        image = QImage(8, 8, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
    }
    if (requestedSize.isValid() && !requestedSize.isEmpty())
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (size)
        *size = image.size();
    return image;
}
