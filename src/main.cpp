// cacsign — view, fill, annotate, and CAC/PIV-sign PDFs.

#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>

#include "backend.h"
#include "cli.h"
#include "pagerenderer.h"
#include "portalfilepicker.h"
#include "theme.h"
#include "translator.h"
#include "xfapageprovider.h"

int main(int argc, char *argv[])
{
    QStringList args;
    for (int i = 1; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);

    // Headless commands never need a display.
    const bool headless = Cli::isCommand(args);
    if (headless)
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("cacsign");
    app.setOrganizationName("cacsign");
    app.setApplicationVersion("0.1.0");

    Translator translator;
    app.installTranslator(&translator);

    if (headless)
        return Cli::run(args);

    if (args.value(0) == "open")
        args.removeFirst();

    // Matches the window to cacsign.desktop, so the compositor (Wayland
    // app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("cacsign");
    app.setWindowIcon(QIcon::fromTheme("cacsign"));

    QQuickStyle::setStyle("Material");

    Theme theme;
    PortalFilePicker picker;
    auto *renderer = new PageRenderer; // owned by the engine
    Backend backend(&picker, renderer);

    QQmlApplicationEngine engine;
    engine.addImageProvider("page", renderer);
    engine.addImageProvider("xfa", new XfaPageProvider([&backend](int page, int width) { return backend.renderXfa(page, width); }));
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!args.isEmpty() && !args.first().startsWith('-'))
        backend.open(QFileInfo(args.first()).absoluteFilePath());

    return app.exec();
}
