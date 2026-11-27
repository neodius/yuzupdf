# Shared by the app and the tests: the bundled PDFium (see deps/pdfium.json
# and bin/fetch-pdfium) and the versions cacsign was built against, which
# `cacsign --version` and the update check report.

PDFIUM = $$PWD/third_party/pdfium
INCLUDEPATH += $$PDFIUM/include
DEFINES += PDF_ENABLE_XFA
LIBS += -L$$PDFIUM/lib -lpdfium
# Installed, libpdfium.so lives in /usr/lib/cacsign; in the source tree, in
# third_party/pdfium/lib next to the build.
QMAKE_LFLAGS += -Wl,-rpath,/usr/lib/cacsign -Wl,-rpath,$$PDFIUM/lib

PDFIUM_TAG = $$system(python3 -I -c \"import json,sys; print(json.load(open(sys.argv[1]))[\'tag\'])\" $$PWD/deps/pdfium.json)
BUILT_POPPLER = $$system(pkg-config --modversion poppler)
BUILT_NSS = $$system(pkg-config --modversion nss)
BUILT_QT = $$[QT_VERSION]
BUILT_COMMIT = $$system(git -C $$PWD rev-parse --short HEAD 2>/dev/null)
DEFINES += CACSIGN_PDFIUM_VERSION=\\\"$$PDFIUM_TAG\\\" \
           CACSIGN_BUILT_POPPLER=\\\"$$BUILT_POPPLER\\\" \
           CACSIGN_BUILT_NSS=\\\"$$BUILT_NSS\\\" \
           CACSIGN_BUILT_QT=\\\"$$BUILT_QT\\\" \
           CACSIGN_BUILT_COMMIT=\\\"$$BUILT_COMMIT\\\" \
           CACSIGN_SOURCE_DIR=\\\"$$PWD\\\"
