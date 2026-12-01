QT += core gui qml quick quickcontrols2 dbus concurrent testlib xml
CONFIG += c++20 testcase link_pkgconfig
PKGCONFIG += poppler-qt6 poppler nss
TARGET = yuzupdf_tests
TEMPLATE = app

INCLUDEPATH += ../src
DEFINES += FIXTURE=\\\"$$PWD/fixtures/form.pdf\\\" FIXTURE_DIR=\\\"$$PWD/fixtures\\\"

HEADERS += ../src/backend.h ../src/filepicker.h ../src/pagerenderer.h ../src/pdfops.h ../src/pdftools.h ../src/annotedit.h ../src/signer.h \
           ../src/theme.h ../src/translator.h ../src/xfa.h ../src/xfaengine.h ../src/updater.h ../src/appsetup.h ../src/signaturelooks.h ../src/signfield.h
SOURCES += yuzupdf_tests.cpp ../src/backend.cpp ../src/pagerenderer.cpp ../src/pdfops.cpp ../src/pdftools.cpp ../src/annotedit.cpp ../src/signer.cpp \
           ../src/theme.cpp ../src/translator.cpp ../src/xfa.cpp ../src/xfaengine.cpp ../src/updater.cpp ../src/appsetup.cpp ../src/signaturelooks.cpp ../src/signfield.cpp

RESOURCES += ../src/fonts.qrc

include(../deps.pri)
