#pragma once

#include <QQuickImageProvider>
#include <functional>

// Pages of a dynamic XFA form as image://xfa/<revision>/<page>/<width>.
// Synchronous on purpose: QML asks from the GUI thread (the Image has
// asynchronous: false), which is the only thread PDFium may be used from.
class XfaPageProvider : public QQuickImageProvider {
public:
    explicit XfaPageProvider(std::function<QImage(int, int)> render)
        : QQuickImageProvider(QQuickImageProvider::Image), m_render(std::move(render))
    {
    }

    QImage requestImage(const QString &id, QSize *size, const QSize &) override
    {
        const QStringList parts = id.split('/');
        const QImage image = m_render(parts.value(1).toInt(), qBound(16, parts.value(2).toInt(), 8000));
        if (size)
            *size = image.size();
        return image;
    }

private:
    std::function<QImage(int, int)> m_render;
};
