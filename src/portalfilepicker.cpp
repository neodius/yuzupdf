#include "portalfilepicker.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusObjectPath>
#include <QFileInfo>
#include <QUrl>

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilePicker::Rule &rule)
{
    argument.beginStructure();
    argument << rule.type << rule.pattern;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilePicker::Rule &rule)
{
    argument.beginStructure();
    argument >> rule.type >> rule.pattern;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilePicker::Filter &filter)
{
    argument.beginStructure();
    argument << filter.name << filter.rules;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilePicker::Filter &filter)
{
    argument.beginStructure();
    argument >> filter.name >> filter.rules;
    argument.endStructure();
    return argument;
}

namespace {

const QString service = "org.freedesktop.portal.Desktop";
const QString path = "/org/freedesktop/portal/desktop";
const QString interface = "org.freedesktop.portal.FileChooser";

QList<PortalFilePicker::Filter> pdfFilters()
{
    return {{QObject::tr("PDF documents"), {{0, "*.pdf"}, {0, "*.PDF"}, {1, "application/pdf"}}}};
}

} // namespace

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent)
{
    qDBusRegisterMetaType<Rule>();
    qDBusRegisterMetaType<QList<Rule>>();
    qDBusRegisterMetaType<Filter>();
    qDBusRegisterMetaType<QList<Filter>>();
}

void PortalFilePicker::openPdf(const QString &tag, const QString &title)
{
    const auto filters = pdfFilters();
    request("OpenFile", tag, title,
            {{"filters", QVariant::fromValue(filters)}, {"current_filter", QVariant::fromValue(filters.first())}});
}

void PortalFilePicker::openImage(const QString &tag, const QString &title)
{
    const QList<Filter> filters{{tr("Pictures"),
                                 {{0, "*.png"}, {0, "*.PNG"}, {0, "*.jpg"}, {0, "*.jpeg"}, {0, "*.JPG"},
                                  {1, "image/png"}, {1, "image/jpeg"}}}};
    request("OpenFile", tag, title,
            {{"filters", QVariant::fromValue(filters)}, {"current_filter", QVariant::fromValue(filters.first())}});
}

void PortalFilePicker::openFiles(const QString &tag, const QString &title, const QString &kind)
{
    QList<Filter> filters = pdfFilters();
    if (kind == "image") {
        Filter pictures{tr("Pictures"), {}};
        for (const char *glob : {"*.png", "*.PNG", "*.jpg", "*.jpeg", "*.JPG", "*.JPEG", "*.tif", "*.tiff", "*.webp", "*.bmp"})
            pictures.rules << Rule{0, glob};
        for (const char *mime : {"image/png", "image/jpeg", "image/tiff", "image/webp"})
            pictures.rules << Rule{1, mime};
        filters = {pictures};
    }
    m_many.insert(tag);
    request("OpenFile", tag, title,
            {{"multiple", true},
             {"filters", QVariant::fromValue(filters)},
             {"current_filter", QVariant::fromValue(filters.first())}});
}

void PortalFilePicker::chooseFolder(const QString &tag, const QString &title)
{
    request("OpenFile", tag, title, {{"directory", true}});
}

void PortalFilePicker::saveFile(const QString &tag, const QString &title, const QString &suggestedPath,
                                const QString &filterName, const QStringList &patterns)
{
    const QFileInfo suggested(suggestedPath);
    QByteArray folder = suggested.absolutePath().toUtf8();
    folder.append('\0');
    Filter filter{filterName, {}};
    for (const QString &pattern : patterns)
        filter.rules << Rule{0, pattern};
    const QList<Filter> filters{filter};
    request("SaveFile", tag, title,
            {{"current_name", suggested.fileName()},
             {"current_folder", folder},
             {"filters", QVariant::fromValue(filters)},
             {"current_filter", QVariant::fromValue(filter)}});
}

void PortalFilePicker::savePdf(const QString &tag, const QString &title, const QString &suggestedPath)
{
    const QFileInfo suggested(suggestedPath);
    QByteArray folder = suggested.absolutePath().toUtf8();
    folder.append('\0'); // the portal wants a NUL-terminated byte string
    const auto filters = pdfFilters();
    request("SaveFile", tag, title,
            {{"current_name", suggested.fileName()},
             {"current_folder", folder},
             {"filters", QVariant::fromValue(filters)},
             {"current_filter", QVariant::fromValue(filters.first())}});
}

void PortalFilePicker::request(const QString &method, const QString &tag, const QString &title, QVariantMap options)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tag, tr("The file dialog needs a D-Bus session, and there isn't one."));
        return;
    }

    // Subscribe to the Response before asking, at the request path the portal
    // will use for our token, so a fast answer can't be missed.
    const QString token = QString("yuzupdf%1").arg(++m_counter);
    const QString sender = bus.baseService().mid(1).replace('.', '_');
    const QString handle = QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    options.insert("handle_token", token);
    options.insert("modal", true);
    m_tags.insert(handle, tag);
    bus.connect(service, handle, "org.freedesktop.portal.Request", "Response", this,
                SLOT(onResponse(uint, QVariantMap)));

    QDBusMessage message = QDBusMessage::createMethodCall(service, path, interface, method);
    message << QString() << title << options;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, handle, tag] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (reply.isError()) {
            m_tags.remove(handle);
            emit failed(tag, tr("The file dialog isn't available (is xdg-desktop-portal running?): %1")
                                 .arg(reply.error().message()));
            return;
        }
        // Older portals pick their own path; listen there as well.
        const QString actual = reply.value().path();
        if (actual != handle) {
            m_tags.insert(actual, m_tags.take(handle));
            QDBusConnection::sessionBus().connect(service, actual, "org.freedesktop.portal.Request", "Response", this,
                                                  SLOT(onResponse(uint, QVariantMap)));
        }
    });
}

void PortalFilePicker::onResponse(uint response, const QVariantMap &results)
{
    // The Response arrives on the request object; which one is in its path.
    QString path = calledFromDBus() ? message().path() : QString();
    if (!m_tags.contains(path)) {
        if (m_tags.size() != 1)
            return;
        path = m_tags.begin().key();
    }
    const QString tag = m_tags.take(path);
    QDBusConnection::sessionBus().disconnect(service, path, "org.freedesktop.portal.Request", "Response", this,
                                             SLOT(onResponse(uint, QVariantMap)));

    const bool many = m_many.remove(tag);
    if (response == 1) {
        emit cancelled(tag);
        return;
    }
    const QStringList uris = results.value("uris").toStringList();
    if (response != 0 || uris.isEmpty()) {
        emit failed(tag, tr("The file dialog closed with an error."));
        return;
    }
    if (many) {
        QStringList paths;
        for (const QString &uri : uris)
            paths << QUrl(uri).toLocalFile();
        emit pickedMany(tag, paths);
        return;
    }
    emit picked(tag, QUrl(uris.first()).toLocalFile());
}
