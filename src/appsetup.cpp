#include "appsetup.h"

#include <QQmlApplicationEngine>

#include "backend.h"
#include "pagerenderer.h"
#include "xfapageprovider.h"

void registerPageProviders(QQmlApplicationEngine &engine, Backend &backend, PageRenderer *renderer)
{
    engine.addImageProvider("page", renderer); // the engine owns both
    // Dynamic XFA pages come from PDFium, on the GUI thread.
    engine.addImageProvider("xfa", new XfaPageProvider([&backend](int page, int width) {
        return backend.renderXfa(page, width);
    }));
}
