#pragma once

#include <QHash>
#include <QMutex>
#include <QQuickAsyncImageProvider>
#include <QThreadPool>
#include <memory>

namespace Poppler {
class Document;
}

// Renders pages for QML as image://page/<generation>/<page>/<width in px>.
// Each document version is a separate file, and the renderer opens its own
// Poppler document for it, so rendering in the background never shares
// state with the edits happening on the GUI thread.
class PageRenderer : public QQuickAsyncImageProvider {
public:
    PageRenderer();
    ~PageRenderer() override;

    void setSource(int generation, const QString &path, const QByteArray &password);
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

    // Used by the render jobs; serialised so one Poppler document is only
    // ever used by one thread at a time.
    QImage render(int generation, int page, int width);

private:
    QMutex m_mutex;
    QHash<int, QString> m_paths;
    QByteArray m_password;
    int m_loadedGeneration = -1;
    std::unique_ptr<Poppler::Document> m_document;
    QThreadPool m_pool;
};
