#pragma once

// Is this build of YuzuPDF current? Compares what it was built with (baked
// in by deps.pri) against the system libraries installed now, the newest
// PDFium release, and the source repository on GitHub. The fix for all of
// them is the same: bin/update, which the app can open in a terminal.

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QObject>
#include <QVariantList>

class Updater : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY changed)
    Q_PROPERTY(QString checkedAt READ checkedAt NOTIFY changed)
    Q_PROPERTY(QString sourceDir READ sourceDir CONSTANT)
    Q_PROPERTY(bool sourceAvailable READ sourceAvailable CONSTANT)
    Q_PROPERTY(QString versionText READ versionText CONSTANT)
    // A newer build was installed while this window was open: what's
    // checked is that build, and restarting is what's left to do.
    Q_PROPERTY(bool restartNeeded READ restartNeeded NOTIFY changed)

public:
    struct Item {
        QString name;    // "Poppler", "PDFium", "YuzuPDF"
        QString built;   // what this build has
        QString current; // what's available now
        bool stale = false;
        QString note;
    };

    // What a build was made from, as `yuzupdf --version` prints it.
    struct Build {
        QString commit, pdfium, poppler, nss, qt;
    };
    static Build thisBuild();
    static Build parseVersionText(const QString &text);

    explicit Updater(QObject *parent = nullptr);
    ~Updater() override;

    bool checking() const { return m_watcher.isRunning(); }
    QVariantList items() const;
    bool updateAvailable() const;
    bool restartNeeded() const { return m_restartNeeded; }
    QString checkedAt() const;
    static QString sourceDir();
    static bool sourceAvailable();
    static QString versionText();

    // Network checks (PDFium, GitHub) are skipped when `offline`.
    Q_INVOKABLE void check(bool offline = false);
    // Opens a terminal running bin/update; false with an error when the
    // source checkout or a terminal is missing.
    Q_INVOKABLE bool runUpdate();
    // Starts the installed YuzuPDF (opening `file`, if any); the window
    // then quits.
    Q_INVOKABLE bool restart(const QString &file);

    // The checks themselves, synchronous, for `yuzupdf update-check`.
    static QList<Item> checkLibraries(const Build &build = thisBuild());
    static Item checkPdfium(const Build &build = thisBuild());
    static Item checkSource(const Build &build = thisBuild());

signals:
    void changed();
    void errorOccurred(const QString &message);

private:
    // The installed build, when the program on disk was replaced since
    // this one started; otherwise this build.
    Build installedBuild() const;

    QString m_exePath;
    QDateTime m_exeStamp;
    QFileSystemWatcher m_exeWatcher;
    bool m_restartNeeded = false;
    QList<Item> m_items;
    QFutureWatcher<std::pair<QList<Item>, bool>> m_watcher;
};
