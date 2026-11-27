#include "pagerenderer.h"

#include <QImage>
#include <QPainter>
#include <QRunnable>
#include <poppler-qt6.h>

#include "pdfops.h"

namespace {

class RenderResponse : public QQuickImageResponse, public QRunnable {
public:
    RenderResponse(PageRenderer *renderer, int generation, int page, int width)
        : m_renderer(renderer), m_generation(generation), m_page(page), m_width(width)
    {
        setAutoDelete(false);
    }

    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }

    void run() override
    {
        m_image = m_renderer->render(m_generation, m_page, m_width);
        emit finished();
    }

private:
    PageRenderer *m_renderer;
    int m_generation, m_page, m_width;
    QImage m_image;
};

} // namespace

PageRenderer::PageRenderer()
{
    // One thread: Poppler documents aren't safe to share between threads, and
    // pages render fast enough in order.
    m_pool.setMaxThreadCount(1);
}

PageRenderer::~PageRenderer()
{
    m_pool.clear();
    m_pool.waitForDone();
}

void PageRenderer::setSource(int generation, const QString &path, const QByteArray &password)
{
    QMutexLocker lock(&m_mutex);
    m_paths.insert(generation, path);
    m_password = password;
}

QQuickImageResponse *PageRenderer::requestImageResponse(const QString &id, const QSize &)
{
    const QStringList parts = id.split('/');
    auto *response = new RenderResponse(this, parts.value(0).toInt(), parts.value(1).toInt(),
                                        qBound(16, parts.value(2).toInt(), 8000));
    m_pool.start(response);
    return response;
}

QImage PageRenderer::render(int generation, int pageIndex, int width)
{
    QMutexLocker lock(&m_mutex);
    if (generation != m_loadedGeneration) {
        m_document.reset();
        const QString path = m_paths.value(generation);
        if (path.isEmpty())
            return {};
        QString error;
        m_document = PdfOps::load(path, m_password, &error);
        m_loadedGeneration = generation;
    }
    if (!m_document || pageIndex < 0 || pageIndex >= m_document->numPages())
        return {};
    auto page = m_document->page(pageIndex);
    if (!page)
        return {};
    const QSizeF points = page->pageSizeF();
    const double dpi = width * 72.0 / qMax(1.0, points.width());
    QImage image = page->renderToImage(dpi, dpi);
    if (image.isNull())
        return {};
    // Pages without a background are transparent; paper is white.
    if (image.hasAlphaChannel()) {
        QImage paper(image.size(), QImage::Format_ARGB32_Premultiplied);
        paper.fill(Qt::white);
        QPainter painter(&paper);
        painter.drawImage(0, 0, image);
        painter.end();
        return paper;
    }
    return image;
}
