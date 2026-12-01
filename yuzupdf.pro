QT += core gui qml quick quickcontrols2 dbus concurrent xml

CONFIG += c++20 release link_pkgconfig
PKGCONFIG += poppler-qt6 poppler nss
TARGET = yuzupdf
TEMPLATE = app

HEADERS += \
    src/backend.h \
    src/cli.h \
    src/filepicker.h \
    src/pagerenderer.h \
    src/pdfops.h \
    src/pdftools.h \
    src/annotedit.h \
    src/portalfilepicker.h \
    src/signer.h \
    src/theme.h \
    src/translator.h \
    src/xfa.h \
    src/xfaengine.h \
    src/xfapageprovider.h \
    src/updater.h \
    src/appsetup.h \
    src/signaturelooks.h \
    src/signfield.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/cli.cpp \
    src/pagerenderer.cpp \
    src/pdfops.cpp \
    src/pdftools.cpp \
    src/annotedit.cpp \
    src/portalfilepicker.cpp \
    src/signer.cpp \
    src/theme.cpp \
    src/translator.cpp \
    src/xfa.cpp \
    src/xfaengine.cpp \
    src/updater.cpp \
    src/appsetup.cpp \
    src/signaturelooks.cpp \
    src/signfield.cpp

RESOURCES += src/resources.qrc src/fonts.qrc

include(deps.pri)
