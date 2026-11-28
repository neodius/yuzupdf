// yuzupdf — view, fill, annotate, and CAC/PIV-sign PDFs.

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
#include "updater.h"
#include "appsetup.h"
#include "signaturelooks.h"
#include <QDateTime>
#include <QSettings>
#include <QTimer>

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
    app.setApplicationName("yuzupdf");
    app.setOrganizationName("yuzupdf");
    app.setApplicationVersion(YUZUPDF_VERSION);

    Translator translator;
    app.installTranslator(&translator);

    if (headless)
        return Cli::run(args);

    if (args.value(0) == "open")
        args.removeFirst();

    // Matches the window to yuzupdf.desktop, so the compositor (Wayland
    // app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("yuzupdf");
    app.setWindowIcon(QIcon::fromTheme("yuzupdf"));

    QQuickStyle::setStyle("Material");
    SignatureLooks::registerFonts();

    Theme theme;
    PortalFilePicker picker;
    auto *renderer = new PageRenderer; // owned by the engine
    Backend backend(&picker, renderer);

    Updater updater; // before the engine, so it outlives the QML that uses it
    QQmlApplicationEngine engine;
    registerPageProviders(engine, backend, renderer);
    engine.addImageProvider("signature", new SignatureImageProvider(backend.looks()));
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("updater", &updater);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!args.isEmpty() && !args.first().startsWith('-'))
        backend.open(QFileInfo(args.first()).absoluteFilePath());

    // Local libraries every start; GitHub at most twice a day.
    QTimer::singleShot(3000, &updater, [&updater] {
        const QDateTime last = QSettings().value("updates/checkedAt").toDateTime();
        updater.check(last.isValid() && last.secsTo(QDateTime::currentDateTime()) < 12 * 3600);
    });

    return app.exec();
}
