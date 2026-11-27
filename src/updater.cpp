#include "updater.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>

namespace {

struct Run {
    int code = -1;
    QString out;
};

Run run(const QString &program, const QStringList &args, const QString &dir = {}, int timeout = 20000)
{
    Run result;
    if (QStandardPaths::findExecutable(program).isEmpty() && !QFileInfo(program).isExecutable())
        return result;
    QProcess process;
    if (!dir.isEmpty())
        process.setWorkingDirectory(dir);
    process.start(program, args);
    if (!process.waitForStarted(5000))
        return result;
    process.closeWriteChannel();
    if (!process.waitForFinished(timeout)) {
        process.kill();
        process.waitForFinished(1000);
        return result;
    }
    result.code = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    result.out = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    return result;
}

// "26.10.0-1" -> "26.10.0": a pkgrel bump doesn't change the ABI.
QString installed(const QString &package)
{
    const Run r = run("pacman", {"-Q", package});
    if (r.code != 0)
        return {};
    return r.out.section(' ', 1).section('-', 0, 0);
}

// git through gh, so a broken credential helper in the global config
// doesn't stop the fetch.
QStringList gitArgs(const QStringList &args)
{
    const QString gh = QStandardPaths::findExecutable("gh");
    if (gh.isEmpty())
        return args;
    return QStringList{"-c", "credential.helper=", "-c", "credential.helper=!" + gh + " auth git-credential"} + args;
}

QVariantMap toMap(const Updater::Item &item)
{
    return {{"name", item.name}, {"built", item.built}, {"current", item.current},
            {"stale", item.stale}, {"note", item.note}};
}

} // namespace

Updater::Updater(QObject *parent) : QObject(parent)
{
    connect(&m_watcher, &QFutureWatcherBase::finished, this, [this] {
        m_items = m_watcher.result();
        QSettings().setValue("updates/checkedAt", QDateTime::currentDateTime());
        emit changed();
    });
}

Updater::~Updater()
{
    m_watcher.waitForFinished();
}

QString Updater::sourceDir()
{
    return QStringLiteral(YUZUPDF_SOURCE_DIR);
}

bool Updater::sourceAvailable()
{
    return QFileInfo(sourceDir() + "/bin/update").isExecutable();
}

QString Updater::versionText()
{
    return QStringLiteral("YuzuPDF %1 (%2)\nPDFium %3\nBuilt with Poppler %4, NSS %5, Qt %6")
        .arg(QStringLiteral(YUZUPDF_VERSION), QStringLiteral(YUZUPDF_BUILT_COMMIT), QStringLiteral(YUZUPDF_PDFIUM_VERSION),
             QStringLiteral(YUZUPDF_BUILT_POPPLER), QStringLiteral(YUZUPDF_BUILT_NSS), QStringLiteral(YUZUPDF_BUILT_QT));
}

QVariantList Updater::items() const
{
    QVariantList list;
    for (const Item &item : m_items)
        list << toMap(item);
    return list;
}

bool Updater::updateAvailable() const
{
    for (const Item &item : m_items)
        if (item.stale)
            return true;
    return false;
}

QString Updater::checkedAt() const
{
    const QDateTime when = QSettings().value("updates/checkedAt").toDateTime();
    return when.isValid() ? QLocale().toString(when, QLocale::ShortFormat) : QString();
}

QList<Updater::Item> Updater::checkLibraries()
{
    // Poppler's core API and NSS are linked directly and Qt's private ABI
    // changes between versions, so a new version of any of them needs a
    // rebuild. OpenSC, pcscd, and qpdf are only run, so they don't.
    QList<Item> items;
    const QList<std::pair<QString, std::pair<QString, QString>>> libraries{
        {"Poppler", {"poppler", QStringLiteral(YUZUPDF_BUILT_POPPLER)}},
        {"NSS", {"nss", QStringLiteral(YUZUPDF_BUILT_NSS)}},
        {"Qt", {"qt6-base", QStringLiteral(YUZUPDF_BUILT_QT)}},
    };
    for (const auto &[name, package] : libraries) {
        Item item;
        item.name = name;
        item.built = package.second;
        item.current = installed(package.first);
        item.stale = !item.current.isEmpty() && item.current != item.built;
        item.note = item.stale ? QObject::tr("Updated on this system since YuzuPDF was built; rebuild to match.")
                               : QObject::tr("Same version YuzuPDF was built with.");
        items << item;
    }
    return items;
}

Updater::Item Updater::checkPdfium()
{
    Item item;
    item.name = "PDFium";
    item.built = QStringLiteral(YUZUPDF_PDFIUM_VERSION);
    const Run r = run("curl", {"-fsSL", "--max-time", "15", "https://api.github.com/repos/bblanchon/pdfium-binaries/releases/latest"});
    item.current = QJsonDocument::fromJson(r.out.toUtf8()).object().value("tag_name").toString();
    if (item.current.isEmpty()) {
        item.note = QObject::tr("Couldn't reach GitHub to check.");
        return item;
    }
    item.stale = item.current != item.built;
    item.note = item.stale ? QObject::tr("A newer PDFium (XFA engine) is out.") : QObject::tr("The newest release.");
    return item;
}

Updater::Item Updater::checkSource()
{
    Item item;
    item.name = "YuzuPDF";
    item.built = QStringLiteral(YUZUPDF_VERSION) + " (" + QStringLiteral(YUZUPDF_BUILT_COMMIT) + ")";
    const QString dir = sourceDir();
    if (run("git", {"-C", dir, "rev-parse", "--git-dir"}).code != 0) {
        item.note = QObject::tr("The source checkout isn't at %1.").arg(dir);
        return item;
    }
    const QString branch = run("git", {"-C", dir, "rev-parse", "--abbrev-ref", "HEAD"}).out;
    const QString head = run("git", {"-C", dir, "rev-parse", "--short", "HEAD"}).out;
    const bool fetched = run("git", gitArgs({"-C", dir, "fetch", "-q", "origin", branch}), {}, 30000).code == 0;
    const int behind = run("git", {"-C", dir, "rev-list", "--count", "HEAD..origin/" + branch}).out.toInt();
    const bool dirty = !run("git", {"-C", dir, "status", "--porcelain", "--untracked-files=no"}).out.isEmpty();
    const QString builtCommit = QStringLiteral(YUZUPDF_BUILT_COMMIT).section('-', 0, 0);
    item.current = head + (behind > 0 ? QObject::tr(" + %n on GitHub", "", behind) : QString());
    QStringList notes;
    if (behind > 0)
        notes << QObject::tr("%n new commit(s) on GitHub.", "", behind);
    if (!head.isEmpty() && head != builtCommit)
        notes << QObject::tr("Commits in %1 that aren't built yet.").arg(dir);
    if (dirty)
        notes << QObject::tr("Uncommitted changes in %1 (they're included when you update).").arg(dir);
    if (!fetched)
        notes << QObject::tr("Couldn't reach GitHub to check.");
    item.stale = behind > 0 || (!head.isEmpty() && head != builtCommit);
    item.note = notes.isEmpty() ? QObject::tr("Built from the latest commit.") : notes.join(' ');
    return item;
}

void Updater::check(bool offline)
{
    if (m_watcher.isRunning())
        return;
    m_watcher.setFuture(QtConcurrent::run([offline] {
        QList<Item> items;
        if (!offline) {
            items << checkSource();
            items << checkPdfium();
        }
        items << checkLibraries();
        return items;
    }));
    emit changed();
}

bool Updater::runUpdate()
{
    if (!sourceAvailable()) {
        emit errorOccurred(tr("bin/update isn't at %1. Clone github.com/neodius/yuzupdf there to update.").arg(sourceDir()));
        return false;
    }
    const QString terminal = QStandardPaths::findExecutable("xdg-terminal-exec");
    if (terminal.isEmpty()) {
        emit errorOccurred(tr("No terminal launcher (xdg-terminal-exec) was found. Run %1/bin/update yourself.").arg(sourceDir()));
        return false;
    }
    // The terminal stays open at the end so the result can be read, and
    // because the install step asks for a password.
    const QString script = QStringLiteral(
        "\"$0\"/bin/update; status=$?; echo; read -r -p 'Press Enter to close this window. ' _; exit $status");
    if (!QProcess::startDetached(terminal, {"bash", "-c", script, sourceDir()})) {
        emit errorOccurred(tr("The terminal couldn't be opened."));
        return false;
    }
    return true;
}
