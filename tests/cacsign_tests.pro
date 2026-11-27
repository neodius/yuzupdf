QT += core gui qml quick quickcontrols2 dbus concurrent testlib
CONFIG += c++17 testcase link_pkgconfig
PKGCONFIG += poppler-qt6 nss
TARGET = cacsign_tests
TEMPLATE = app

INCLUDEPATH += ../src
DEFINES += FIXTURE=\\\"$$PWD/fixtures/form.pdf\\\"

HEADERS += ../src/backend.h ../src/filepicker.h ../src/pagerenderer.h ../src/pdfops.h ../src/signer.h \
           ../src/theme.h ../src/translator.h
SOURCES += cacsign_tests.cpp ../src/backend.cpp ../src/pagerenderer.cpp ../src/pdfops.cpp ../src/signer.cpp \
           ../src/theme.cpp ../src/translator.cpp
