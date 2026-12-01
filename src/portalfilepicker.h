#pragma once

#include <QDBusArgument>
#include <QDBusContext>
#include <QHash>
#include <QList>
#include <QSet>
#include <QVariantMap>

#include "filepicker.h"

// org.freedesktop.portal.FileChooser over D-Bus, so the dialog is the
// desktop's own and sandboxes are respected.
class PortalFilePicker : public FilePicker, protected QDBusContext {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);

    void openPdf(const QString &tag, const QString &title) override;
    void savePdf(const QString &tag, const QString &title, const QString &suggestedPath) override;
    void openImage(const QString &tag, const QString &title) override;
    void openFiles(const QString &tag, const QString &title, const QString &kind) override;
    void chooseFolder(const QString &tag, const QString &title) override;
    void saveFile(const QString &tag, const QString &title, const QString &suggestedPath, const QString &filterName,
                  const QStringList &patterns) override;

    struct Rule {
        uint type = 0; // 0 glob, 1 MIME type
        QString pattern;
    };
    struct Filter {
        QString name;
        QList<Rule> rules;
    };

private slots:
    void onResponse(uint response, const QVariantMap &results);

private:
    void request(const QString &method, const QString &tag, const QString &title, QVariantMap options);

    QHash<QString, QString> m_tags; // request object path -> tag
    QSet<QString> m_many;           // tags that answer with pickedMany
    int m_counter = 0;
};

Q_DECLARE_METATYPE(PortalFilePicker::Rule)
Q_DECLARE_METATYPE(PortalFilePicker::Filter)
