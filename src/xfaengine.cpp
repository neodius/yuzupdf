#include "xfaengine.h"
#include "xfa.h"

#include <QDateTime>
#include <QFile>
#include <QObject>
#include <cstring>
#include <fpdf_formfill.h>
#include <fpdf_fwlevent.h>
#include <fpdf_save.h>
#include <fpdfview.h>
#include <algorithm>
#include <optional>
#include <vector>

namespace {

struct FileWriter : FPDF_FILEWRITE {
    QFile *file;
};

// PDFium starts once per process (its V8 with it) and stays up; shutting V8
// down at exit only invites crashes in other teardown.
void initLibrary()
{
    static bool started = false;
    if (started)
        return;
    started = true;
    FPDF_LIBRARY_CONFIG config {};
    config.version = 2;
    FPDF_InitLibraryWithConfig(&config);
}

int fwlFlags(Qt::KeyboardModifiers modifiers, Qt::MouseButtons buttons = {})
{
    int flags = 0;
    if (modifiers & Qt::ShiftModifier)
        flags |= FWL_EVENTFLAG_ShiftKey;
    if (modifiers & Qt::ControlModifier)
        flags |= FWL_EVENTFLAG_ControlKey;
    if (modifiers & Qt::AltModifier)
        flags |= FWL_EVENTFLAG_AltKey;
    if (modifiers & Qt::MetaModifier)
        flags |= FWL_EVENTFLAG_MetaKey;
    if (buttons & Qt::LeftButton)
        flags |= FWL_EVENTFLAG_LeftButtonDown;
    if (buttons & Qt::RightButton)
        flags |= FWL_EVENTFLAG_RightButtonDown;
    return flags;
}

int virtualKey(int key)
{
    switch (key) {
    case Qt::Key_Backspace: return FWL_VKEY_Back;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: return FWL_VKEY_Tab;
    case Qt::Key_Return:
    case Qt::Key_Enter: return FWL_VKEY_Return;
    case Qt::Key_Escape: return FWL_VKEY_Escape;
    case Qt::Key_Space: return FWL_VKEY_Space;
    case Qt::Key_PageUp: return FWL_VKEY_Prior;
    case Qt::Key_PageDown: return FWL_VKEY_Next;
    case Qt::Key_End: return FWL_VKEY_End;
    case Qt::Key_Home: return FWL_VKEY_Home;
    case Qt::Key_Left: return FWL_VKEY_Left;
    case Qt::Key_Up: return FWL_VKEY_Up;
    case Qt::Key_Right: return FWL_VKEY_Right;
    case Qt::Key_Down: return FWL_VKEY_Down;
    case Qt::Key_Insert: return FWL_VKEY_Insert;
    case Qt::Key_Delete: return FWL_VKEY_Delete;
    default:
        if (key >= Qt::Key_A && key <= Qt::Key_Z)
            return FWL_VKEY_A + (key - Qt::Key_A);
        if (key >= Qt::Key_0 && key <= Qt::Key_9)
            return FWL_VKEY_0 + (key - Qt::Key_0);
        return 0;
    }
}

int writeUtf16(const QString &text, void *buffer, int length)
{
    const int need = int((text.size() + 1) * sizeof(char16_t));
    if (buffer && length >= need)
        std::memcpy(buffer, text.utf16(), need);
    return need;
}

QString fromWide(FPDF_WIDESTRING text)
{
    return text ? QString::fromUtf16(reinterpret_cast<const char16_t *>(text)) : QString();
}

} // namespace

struct XfaEngine::Private {
    struct Info : FPDF_FORMFILLINFO {
        Private *d;
    };
    struct Js : IPDF_JSPLATFORM {
        Private *d;
    };

    XfaEngine *q;
    Info info {};
    Js js {};
    FPDF_DOCUMENT doc = nullptr;
    FPDF_FORMHANDLE form = nullptr;
    std::vector<FPDF_PAGE> pages;
    QHash<int, QTimer *> timers;
    int nextTimer = 1;
    bool focused = false;
    QList<Xfa::SignatureSlot> signatureSlots;           // from the template
    std::optional<QList<SignatureField>> signatureCache; // as laid out

    static Private *of(FPDF_FORMFILLINFO *info) { return static_cast<Info *>(info)->d; }
    static Private *of(IPDF_JSPLATFORM *js) { return static_cast<Js *>(js)->d; }

    int indexOf(FPDF_PAGE page) const
    {
        for (int i = 0; i < int(pages.size()); ++i)
            if (pages[i] == page)
                return i;
        return -1;
    }

    void setup()
    {
        std::memset(static_cast<FPDF_FORMFILLINFO *>(&info), 0, sizeof(FPDF_FORMFILLINFO));
        info.d = this;
        info.version = 2; // required for XFA
        info.xfa_disabled = 0;

        info.FFI_Invalidate = [](FPDF_FORMFILLINFO *self, FPDF_PAGE page, double, double, double, double) {
            Private *d = of(self);
            emit d->q->invalidated(d->indexOf(page));
        };
        info.FFI_SetCursor = [](FPDF_FORMFILLINFO *self, int type) {
            const int shape = type == FXCT_VBEAM ? Qt::IBeamCursor : type == FXCT_HAND ? Qt::PointingHandCursor
                                                                                       : Qt::ArrowCursor;
            emit of(self)->q->cursorChanged(shape);
        };
        info.FFI_SetTimer = [](FPDF_FORMFILLINFO *self, int elapse, TimerCallback callback) -> int {
            Private *d = of(self);
            const int id = d->nextTimer++;
            auto *timer = new QTimer(d->q);
            timer->setInterval(elapse);
            QObject::connect(timer, &QTimer::timeout, d->q, [callback, id] { callback(id); });
            d->timers.insert(id, timer);
            timer->start();
            return id;
        };
        info.FFI_KillTimer = [](FPDF_FORMFILLINFO *self, int id) {
            if (QTimer *timer = of(self)->timers.take(id)) {
                timer->stop();
                timer->deleteLater();
            }
        };
        info.FFI_GetLocalTime = [](FPDF_FORMFILLINFO *) {
            const QDateTime now = QDateTime::currentDateTime();
            FPDF_SYSTEMTIME t {};
            t.wYear = now.date().year();
            t.wMonth = now.date().month();
            t.wDayOfWeek = now.date().dayOfWeek() % 7;
            t.wDay = now.date().day();
            t.wHour = now.time().hour();
            t.wMinute = now.time().minute();
            t.wSecond = now.time().second();
            t.wMilliseconds = now.time().msec();
            return t;
        };
        info.FFI_OnChange = [](FPDF_FORMFILLINFO *self) { emit of(self)->q->changed(); };
        info.FFI_GetPage = [](FPDF_FORMFILLINFO *self, FPDF_DOCUMENT, int index) -> FPDF_PAGE {
            Private *d = of(self);
            return index >= 0 && index < int(d->pages.size()) ? d->pages[index] : nullptr;
        };
        info.FFI_GetCurrentPage = [](FPDF_FORMFILLINFO *self, FPDF_DOCUMENT) -> FPDF_PAGE {
            Private *d = of(self);
            return d->pages.empty() ? nullptr : d->pages.front();
        };
        info.FFI_GetRotation = [](FPDF_FORMFILLINFO *, FPDF_PAGE) { return 0; };
        info.FFI_ExecuteNamedAction = [](FPDF_FORMFILLINFO *, FPDF_BYTESTRING) {};
        info.FFI_SetTextFieldFocus = [](FPDF_FORMFILLINFO *, FPDF_WIDESTRING, FPDF_DWORD, FPDF_BOOL) {};
        info.FFI_DoURIAction = [](FPDF_FORMFILLINFO *, FPDF_BYTESTRING) {};
        info.FFI_DoGoToAction = [](FPDF_FORMFILLINFO *, int, int, float *, int) {};
        info.FFI_DisplayCaret = [](FPDF_FORMFILLINFO *, FPDF_PAGE, FPDF_BOOL, double, double, double, double) {};
        info.FFI_GetCurrentPageIndex = [](FPDF_FORMFILLINFO *, FPDF_DOCUMENT) { return 0; };
        info.FFI_SetCurrentPage = [](FPDF_FORMFILLINFO *, FPDF_DOCUMENT, int) {};
        info.FFI_GotoURL = [](FPDF_FORMFILLINFO *, FPDF_DOCUMENT, FPDF_WIDESTRING) {};
        info.FFI_GetPageViewRect = [](FPDF_FORMFILLINFO *self, FPDF_PAGE page, double *left, double *top,
                                      double *right, double *bottom) {
            *left = 0;
            *top = 0;
            *right = page ? FPDF_GetPageWidthF(page) : 612;
            *bottom = page ? FPDF_GetPageHeightF(page) : 792;
            Q_UNUSED(self)
        };
        info.FFI_PageEvent = [](FPDF_FORMFILLINFO *, int, FPDF_DWORD) {};
        info.FFI_PopupMenu = [](FPDF_FORMFILLINFO *, FPDF_PAGE, FPDF_WIDGET, int, float, float) -> FPDF_BOOL { return 0; };
        // Forms never open, mail, upload, or fetch anything from here.
        info.FFI_OpenFile = [](FPDF_FORMFILLINFO *, int, FPDF_WIDESTRING, const char *) -> FPDF_FILEHANDLER * { return nullptr; };
        info.FFI_EmailTo = [](FPDF_FORMFILLINFO *, FPDF_FILEHANDLER *, FPDF_WIDESTRING, FPDF_WIDESTRING, FPDF_WIDESTRING,
                              FPDF_WIDESTRING, FPDF_WIDESTRING) {};
        info.FFI_UploadTo = [](FPDF_FORMFILLINFO *, FPDF_FILEHANDLER *, int, FPDF_WIDESTRING) {};
        info.FFI_GetPlatform = [](FPDF_FORMFILLINFO *, void *buffer, int length) {
            return writeUtf16("Linux", buffer, length);
        };
        info.FFI_GetLanguage = [](FPDF_FORMFILLINFO *, void *buffer, int length) {
            return writeUtf16(QLocale().bcp47Name(), buffer, length);
        };
        info.FFI_DownloadFromURL = [](FPDF_FORMFILLINFO *, FPDF_WIDESTRING) -> FPDF_FILEHANDLER * { return nullptr; };
        info.FFI_PostRequestURL = [](FPDF_FORMFILLINFO *, FPDF_WIDESTRING, FPDF_WIDESTRING, FPDF_WIDESTRING, FPDF_WIDESTRING,
                                     FPDF_WIDESTRING, FPDF_BSTR *) -> FPDF_BOOL { return 0; };
        info.FFI_PutRequestURL = [](FPDF_FORMFILLINFO *, FPDF_WIDESTRING, FPDF_WIDESTRING, FPDF_WIDESTRING) -> FPDF_BOOL {
            return 0;
        };

        // XFA needs PDFium's JavaScript runtime, which only starts when the
        // embedder supplies this platform.
        std::memset(static_cast<IPDF_JSPLATFORM *>(&js), 0, sizeof(IPDF_JSPLATFORM));
        js.d = this;
        js.version = 3;
        js.app_alert = [](IPDF_JSPLATFORM *self, FPDF_WIDESTRING message, FPDF_WIDESTRING title, int type, int) {
            emit of(self)->q->alert(fromWide(title), fromWide(message));
            // OK for an OK or OK/Cancel box; No for a question, so a script
            // never takes an action the user didn't confirm.
            return type == JSPLATFORM_ALERT_BUTTON_YESNO || type == JSPLATFORM_ALERT_BUTTON_YESNOCANCEL
                       ? JSPLATFORM_ALERT_RETURN_NO
                       : JSPLATFORM_ALERT_RETURN_OK;
        };
        js.app_beep = [](IPDF_JSPLATFORM *, int) {};
        js.app_response = [](IPDF_JSPLATFORM *, FPDF_WIDESTRING, FPDF_WIDESTRING, FPDF_WIDESTRING, FPDF_WIDESTRING,
                             FPDF_BOOL, void *, int) { return -1; };
        js.Doc_getFilePath = [](IPDF_JSPLATFORM *, void *, int) { return 0; };
        js.Doc_mail = [](IPDF_JSPLATFORM *, void *, int, FPDF_BOOL, FPDF_WIDESTRING, FPDF_WIDESTRING, FPDF_WIDESTRING,
                         FPDF_WIDESTRING, FPDF_WIDESTRING) {};
        js.Doc_print = [](IPDF_JSPLATFORM *, FPDF_BOOL, int, int, FPDF_BOOL, FPDF_BOOL, FPDF_BOOL, FPDF_BOOL, FPDF_BOOL) {};
        js.Doc_submitForm = [](IPDF_JSPLATFORM *, void *, int, FPDF_WIDESTRING) {};
        js.Doc_gotoPage = [](IPDF_JSPLATFORM *, int) {};
        js.Field_browse = [](IPDF_JSPLATFORM *, void *, int) { return 0; };
        info.m_pJsPlatform = &js;
    }
};

XfaEngine::XfaEngine(QObject *parent) : QObject(parent), d(std::make_unique<Private>())
{
    d->q = this;
    d->setup();
    // A committed value can grow or move the layout.
    connect(this, &XfaEngine::changed, this, [this] { d->signatureCache.reset(); });
}

XfaEngine::~XfaEngine()
{
    close();
}

bool XfaEngine::generateAppearances(const QString &in, const QString &out, const QByteArray &password, QString *error)
{
    initLibrary();
    FPDF_DOCUMENT doc = FPDF_LoadDocument(QFile::encodeName(in).constData(), password.isEmpty() ? nullptr : password.constData());
    if (!doc) {
        if (error)
            *error = tr("PDFium couldn't open this PDF.");
        return false;
    }
    // Drawing a page with its annotations makes PDFium generate the
    // appearances that are missing and keep them in the document.
    FPDF_BITMAP bitmap = FPDFBitmap_Create(8, 8, 0);
    for (int i = 0; i < FPDF_GetPageCount(doc); ++i) {
        if (FPDF_PAGE page = FPDF_LoadPage(doc, i)) {
            FPDF_RenderPageBitmap(bitmap, page, 0, 0, 8, 8, 0, FPDF_ANNOT);
            FPDF_ClosePage(page);
        }
    }
    FPDFBitmap_Destroy(bitmap);
    QFile file(out);
    bool ok = file.open(QIODevice::WriteOnly | QIODevice::Truncate);
    if (ok) {
        FileWriter writer {};
        writer.version = 1;
        writer.file = &file;
        writer.WriteBlock = [](FPDF_FILEWRITE *self, const void *data, unsigned long size) -> int {
            QFile *f = static_cast<FileWriter *>(self)->file;
            return f->write(static_cast<const char *>(data), qint64(size)) == qint64(size);
        };
        ok = FPDF_SaveAsCopy(doc, &writer, FPDF_NO_INCREMENTAL);
        file.close();
    }
    FPDF_CloseDocument(doc);
    if (!ok && error)
        *error = tr("%1 can't be written.").arg(out);
    return ok;
}

QString XfaEngine::version()
{
    return QStringLiteral(YUZUPDF_PDFIUM_VERSION);
}

bool XfaEngine::open(const QString &path, const QByteArray &password, QString *error)
{
    close();
    initLibrary();
    d->doc = FPDF_LoadDocument(QFile::encodeName(path).constData(), password.isEmpty() ? nullptr : password.constData());
    if (!d->doc) {
        if (error)
            *error = FPDF_GetLastError() == FPDF_ERR_PASSWORD ? tr("That password doesn't open this PDF.")
                                                              : tr("PDFium couldn't open this PDF.");
        return false;
    }
    d->form = FPDFDOC_InitFormFillEnvironment(d->doc, &d->info);
    if (!FPDF_LoadXFA(d->doc)) {
        const unsigned long code = FPDF_GetLastError();
        close();
        if (error)
            *error = code == FPDF_ERR_XFALAYOUT ? tr("PDFium couldn't lay out this XFA form.")
                                                : tr("PDFium couldn't load this XFA form (error %1).").arg(code);
        return false;
    }
    d->signatureSlots = Xfa::signatureFields(path, password);
    FORM_DoDocumentJSAction(d->form);
    FORM_DoDocumentOpenAction(d->form);
    const int count = FPDF_GetPageCount(d->doc);
    for (int i = 0; i < count; ++i) {
        FPDF_PAGE page = FPDF_LoadPage(d->doc, i);
        d->pages.push_back(page);
        if (page) {
            FORM_OnAfterLoadPage(page, d->form);
            FORM_DoPageAAction(page, d->form, FPDFPAGE_AACTION_OPEN);
        }
    }
    return true;
}

void XfaEngine::close()
{
    for (QTimer *timer : std::as_const(d->timers)) {
        timer->stop();
        timer->deleteLater();
    }
    d->timers.clear();
    if (d->form) {
        for (FPDF_PAGE page : d->pages) {
            if (!page)
                continue;
            FORM_DoPageAAction(page, d->form, FPDFPAGE_AACTION_CLOSE);
            FORM_OnBeforeClosePage(page, d->form);
        }
    }
    for (FPDF_PAGE page : d->pages)
        if (page)
            FPDF_ClosePage(page);
    d->pages.clear();
    if (d->form) {
        FPDFDOC_ExitFormFillEnvironment(d->form);
        d->form = nullptr;
    }
    if (d->doc) {
        FPDF_CloseDocument(d->doc);
        d->doc = nullptr;
    }
    d->focused = false;
    d->signatureSlots.clear();
    d->signatureCache.reset();
}

bool XfaEngine::isOpen() const
{
    return d->doc != nullptr;
}

int XfaEngine::pageCount() const
{
    return int(d->pages.size());
}

QSizeF XfaEngine::pageSize(int page) const
{
    if (page < 0 || page >= int(d->pages.size()) || !d->pages[page])
        return {612, 792};
    return {FPDF_GetPageWidthF(d->pages[page]), FPDF_GetPageHeightF(d->pages[page])};
}

QImage XfaEngine::render(int page, int width)
{
    if (page < 0 || page >= int(d->pages.size()) || !d->pages[page] || width <= 0)
        return {};
    const QSizeF size = pageSize(page);
    const int height = qMax(1, int(width * size.height() / size.width() + 0.5));
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(Qt::white);
    FPDF_BITMAP bitmap = FPDFBitmap_CreateEx(width, height, FPDFBitmap_BGRA, image.bits(), int(image.bytesPerLine()));
    FPDF_RenderPageBitmap(bitmap, d->pages[page], 0, 0, width, height, 0, FPDF_ANNOT);
    FPDF_FFLDraw(d->form, bitmap, d->pages[page], 0, 0, width, height, 0, FPDF_ANNOT);
    FPDFBitmap_Destroy(bitmap);
    return image.convertToFormat(QImage::Format_RGB32);
}

int XfaEngine::fieldTypeAt(int page, double x, double y) const
{
    if (page < 0 || page >= int(d->pages.size()) || !d->pages[page])
        return -1;
    return FPDFPage_HasFormFieldAtPoint(d->form, d->pages[page], x, y);
}

QList<XfaEngine::SignatureField> XfaEngine::signatureFields()
{
    if (d->signatureCache)
        return *d->signatureCache;
    QList<SignatureField> boxes;
    // A grid of probes, 3 points apart, gathered into connected boxes; each
    // edge then found to a twentieth of a point between the last probe in
    // and the first out.
    constexpr double step = 3;
    for (int page = 0; page < pageCount(); ++page) {
        const QSizeF size = pageSize(page);
        const int cols = qMax(1, int(size.width() / step)), rows = qMax(1, int(size.height() / step));
        auto at = [&](double x, double y) { return fieldTypeAt(page, x, y) == FPDF_FORMFIELD_XFA_SIGNATURE; };
        std::vector<char> hit(size_t(cols) * rows), seen(hit.size());
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c)
                hit[size_t(r) * cols + c] = at((c + 0.5) * step, (r + 0.5) * step);
        for (int start = 0; start < int(hit.size()); ++start) {
            if (!hit[start] || seen[start])
                continue;
            int c0 = cols, c1 = -1, r0 = rows, r1 = -1;
            std::vector<int> stack{start};
            seen[start] = 1;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                const int r = i / cols, c = i % cols;
                c0 = qMin(c0, c), c1 = qMax(c1, c), r0 = qMin(r0, r), r1 = qMax(r1, r);
                for (const auto &[dr, dc] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
                    const int nr = r + dr, nc = c + dc;
                    const size_t n = size_t(nr) * cols + nc;
                    if (nr < 0 || nr >= rows || nc < 0 || nc >= cols || !hit[n] || seen[n])
                        continue;
                    seen[n] = 1;
                    stack.push_back(int(n));
                }
            }
            const double cx = ((c0 + c1) / 2 + 0.5) * step, cy = ((r0 + r1) / 2 + 0.5) * step;
            auto edge = [&](double inside, double outside, bool horizontal) {
                for (int i = 0; i < 6; ++i) {
                    const double mid = (inside + outside) / 2;
                    if (horizontal ? at(mid, cy) : at(cx, mid))
                        inside = mid;
                    else
                        outside = mid;
                }
                return (inside + outside) / 2;
            };
            const double left = edge((c0 + 0.5) * step, qMax(0.0, (c0 - 0.5) * step), true);
            const double right = edge((c1 + 0.5) * step, qMin(size.width(), (c1 + 1.5) * step), true);
            const double top = edge((r0 + 0.5) * step, qMax(0.0, (r0 - 0.5) * step), false);
            const double bottom = edge((r1 + 0.5) * step, qMin(size.height(), (r1 + 1.5) * step), false);
            // PDFium's hit test reaches a point past each edge of a field.
            QRectF rect(QPointF(left, top), QPointF(right, bottom));
            if (rect.width() > 4 && rect.height() > 4)
                rect.adjust(1, 1, -1, -1);
            boxes << SignatureField{QString(), page, rect};
        }
    }
    std::sort(boxes.begin(), boxes.end(), [](const SignatureField &a, const SignatureField &b) {
        if (a.page != b.page)
            return a.page < b.page;
        if (qAbs(a.rect.top() - b.rect.top()) > 2)
            return a.rect.top() < b.rect.top();
        return a.rect.left() < b.rect.left();
    });

    // In template order: each box takes the next signature field whose
    // fixed size it has (fields a script hid at run time are skipped).
    // Fields that touch (Sig17 over Sig18 over Sig19) come out as one box:
    // a box as wide as the field but taller, or as tall but wider, gives
    // the field its top or left part and goes on with the rest.
    QList<SignatureField> named;
    QList<SignatureField> queue = boxes;
    int next = 0;
    // Within 4 points: the last of a stack of fields can come out a little
    // short where the next part of the form starts.
    auto near = [](double want, double have) { return want <= 0 || qAbs(want - have) < 4; };
    while (!queue.isEmpty()) {
        SignatureField box = queue.takeFirst();
        for (int i = next; i < d->signatureSlots.size(); ++i) {
            const QSizeF want = d->signatureSlots[i].size;
            const bool w = near(want.width(), box.rect.width()), h = near(want.height(), box.rect.height());
            const bool stacked = w && want.height() > 0 && box.rect.height() > want.height() + 3;
            const bool sideBySide = h && want.width() > 0 && box.rect.width() > want.width() + 3;
            if (!(w && h) && !stacked && !sideBySide)
                continue;
            SignatureField field = box;
            field.name = d->signatureSlots[i].name;
            if (stacked) {
                field.rect.setHeight(want.height());
                SignatureField rest = box;
                rest.rect.setTop(box.rect.top() + want.height());
                queue.prepend(rest);
            } else if (sideBySide) {
                field.rect.setWidth(want.width());
                SignatureField rest = box;
                rest.rect.setLeft(box.rect.left() + want.width());
                queue.prepend(rest);
            }
            const QRectF content = field.rect.marginsRemoved(d->signatureSlots[i].inset);
            if (content.width() > 4 && content.height() > 4)
                field.rect = content;
            named << field;
            next = i + 1;
            break;
        }
    }
    d->signatureCache = named;
    return named;
}

QList<XfaEngine::SignatureField> XfaEngine::signatureFields(const QString &path, const QByteArray &password)
{
    XfaEngine engine;
    QString error;
    return engine.open(path, password, &error) ? engine.signatureFields() : QList<SignatureField>();
}

void XfaEngine::mousePress(int page, double x, double y, Qt::MouseButton button, Qt::KeyboardModifiers modifiers)
{
    if (page < 0 || page >= int(d->pages.size()) || !d->pages[page])
        return;
    if (button == Qt::RightButton) {
        FORM_OnRButtonDown(d->form, d->pages[page], fwlFlags(modifiers, Qt::RightButton), x, y);
        return;
    }
    FORM_OnLButtonDown(d->form, d->pages[page], fwlFlags(modifiers, Qt::LeftButton), x, y);
    // Keys go to the form while a field has the focus: a click on a field
    // gives it, a click on empty paper takes it away.
    const bool focused = fieldTypeAt(page, x, y) >= FPDF_FORMFIELD_XFA;
    if (focused != d->focused) {
        d->focused = focused;
        emit focusChanged(focused);
    }
}

void XfaEngine::mouseRelease(int page, double x, double y, Qt::MouseButton button, Qt::KeyboardModifiers modifiers)
{
    if (page < 0 || page >= int(d->pages.size()) || !d->pages[page])
        return;
    if (button == Qt::RightButton)
        FORM_OnRButtonUp(d->form, d->pages[page], fwlFlags(modifiers), x, y);
    else
        FORM_OnLButtonUp(d->form, d->pages[page], fwlFlags(modifiers), x, y);
}

void XfaEngine::mouseMove(int page, double x, double y, Qt::KeyboardModifiers modifiers)
{
    if (page >= 0 && page < int(d->pages.size()) && d->pages[page])
        FORM_OnMouseMove(d->form, d->pages[page], fwlFlags(modifiers), x, y);
}

void XfaEngine::mouseDoubleClick(int page, double x, double y, Qt::KeyboardModifiers modifiers)
{
    if (page >= 0 && page < int(d->pages.size()) && d->pages[page])
        FORM_OnLButtonDoubleClick(d->form, d->pages[page], fwlFlags(modifiers), x, y);
}

void XfaEngine::wheel(int page, double x, double y, int dx, int dy)
{
    if (page < 0 || page >= int(d->pages.size()) || !d->pages[page])
        return;
    FS_POINTF point {float(x), float(y)};
    FORM_OnMouseWheel(d->form, d->pages[page], 0, &point, dx, dy);
}

bool XfaEngine::key(int page, int qtKey, const QString &text, Qt::KeyboardModifiers modifiers)
{
    if (!d->focused || page < 0 || page >= int(d->pages.size()) || !d->pages[page])
        return false;
    FPDF_PAGE p = d->pages[page];
    const int flags = fwlFlags(modifiers | (qtKey == Qt::Key_Backtab ? Qt::ShiftModifier : Qt::NoModifier));
    const int vkey = virtualKey(qtKey);
    if (vkey)
        FORM_OnKeyDown(d->form, p, vkey, flags);
    // Printable characters (and Enter, for multi-line fields) are typed;
    // Ctrl and Alt combinations are commands, not text.
    const bool command = modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    if (!text.isEmpty() && !command && (text.at(0) >= QChar(' ') || text == "\r")) {
        for (QChar c : text)
            FORM_OnChar(d->form, p, c.unicode(), flags);
    }
    if (vkey)
        FORM_OnKeyUp(d->form, p, vkey, flags);
    if (qtKey == Qt::Key_Escape)
        killFocus();
    return true;
}

void XfaEngine::killFocus()
{
    if (d->form)
        FORM_ForceToKillFocus(d->form);
    if (d->focused) {
        d->focused = false;
        emit focusChanged(false);
    }
}

bool XfaEngine::hasFocus() const
{
    return d->focused;
}

bool XfaEngine::save(const QString &path, bool incremental, QString *error)
{
    if (!d->doc)
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = tr("%1 can't be written: %2").arg(path, file.errorString());
        return false;
    }
    FileWriter writer {};
    writer.version = 1;
    writer.file = &file;
    writer.WriteBlock = [](FPDF_FILEWRITE *self, const void *data, unsigned long size) -> int {
        QFile *f = static_cast<FileWriter *>(self)->file;
        return f->write(static_cast<const char *>(data), qint64(size)) == qint64(size);
    };
    const bool ok = FPDF_SaveAsCopy(d->doc, &writer, incremental ? FPDF_INCREMENTAL : FPDF_NO_INCREMENTAL);
    file.close();
    if (!ok && error)
        *error = tr("PDFium couldn't save the form.");
    return ok;
}
