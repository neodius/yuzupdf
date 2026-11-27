#pragma once

// Is this build of YuzuPDF current? Compares what it was built with (baked
// in by deps.pri) against the system libraries installed now, the newest
// PDFium release, and the source repository on GitHub. The fix for all of
// them is the same: bin/update, which the app can open in a terminal.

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

public:
    struct Item {
        QString name;    // "Poppler", "PDFium", "YuzuPDF"
        QString built;   // what this build has
        QString current; // what's available now
        bool stale = false;
        QString note;
    };

    explicit Updater(QObject *parent = nullptr);
    ~Updater() override;

    bool checking() const { return m_watcher.isRunning(); }
    QVariantList items() const;
    bool updateAvailable() const;
    QString checkedAt() const;
    static QString sourceDir();
    static bool sourceAvailable();
    static QString versionText();

    // Network checks (PDFium, GitHub) are skipped when `offline`.
    Q_INVOKABLE void check(bool offline = false);
    // Opens a terminal running bin/update; false with an error when the
    // source checkout or a terminal is missing.
    Q_INVOKABLE bool runUpdate();

    // The checks themselves, synchronous, for `yuzupdf update-check`.
    static QList<Item> checkLibraries();
    static Item checkPdfium();
    static Item checkSource();

signals:
    void changed();
    void errorOccurred(const QString &message);

private:
    QList<Item> m_items;
    QFutureWatcher<QList<Item>> m_watcher;
};
