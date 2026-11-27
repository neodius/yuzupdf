QT += core gui qml quick quickcontrols2 dbus concurrent

CONFIG += c++17 release link_pkgconfig
PKGCONFIG += poppler-qt6 nss
TARGET = cacsign
TEMPLATE = app

HEADERS += \
    src/backend.h \
    src/cli.h \
    src/filepicker.h \
    src/pagerenderer.h \
    src/pdfops.h \
    src/portalfilepicker.h \
    src/signer.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/cli.cpp \
    src/pagerenderer.cpp \
    src/pdfops.cpp \
    src/portalfilepicker.cpp \
    src/signer.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
