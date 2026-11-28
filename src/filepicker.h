#pragma once

// Open and save dialogs, behind an interface so tests can inject a fake.
// The pattern follows Omacut's src/filepicker.h (MIT, David Heinemeier Hansson).

#include <QObject>
#include <QStringList>

class FilePicker : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // Each request answers with exactly one of picked, cancelled, or failed,
    // carrying the tag it was started with.
    virtual void openPdf(const QString &tag, const QString &title) = 0;
    virtual void savePdf(const QString &tag, const QString &title, const QString &suggestedPath) = 0;
    // A PNG or JPEG picture.
    virtual void openImage(const QString &tag, const QString &title)
    {
        Q_UNUSED(title)
        emit failed(tag, tr("There's no file dialog for pictures."));
    }

signals:
    void picked(const QString &tag, const QString &path);
    void cancelled(const QString &tag);
    void failed(const QString &tag, const QString &message);
};
