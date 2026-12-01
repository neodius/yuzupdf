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

    // Several files at once: "pdf" or "image". Answers with pickedMany.
    virtual void openFiles(const QString &tag, const QString &title, const QString &kind)
    {
        Q_UNUSED(title)
        Q_UNUSED(kind)
        emit failed(tag, tr("There's no file dialog for choosing several files."));
    }
    // A folder to write into. Answers with picked.
    virtual void chooseFolder(const QString &tag, const QString &title)
    {
        Q_UNUSED(title)
        emit failed(tag, tr("There's no dialog for choosing a folder."));
    }
    // Saving something other than a PDF: filterName and patterns ("*.txt")
    // describe it.
    virtual void saveFile(const QString &tag, const QString &title, const QString &suggestedPath,
                          const QString &filterName, const QStringList &patterns)
    {
        Q_UNUSED(filterName)
        Q_UNUSED(patterns)
        savePdf(tag, title, suggestedPath);
    }

signals:
    void picked(const QString &tag, const QString &path);
    void pickedMany(const QString &tag, const QStringList &paths);
    void cancelled(const QString &tag);
    void failed(const QString &tag, const QString &message);
};
