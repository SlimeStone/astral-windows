// The shell's surfaces, pictures, power, files that only exist on Linux, and
// the start menu's apps.
#include "win.h"
#include "platform.h"
#include "paths.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <powrprof.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wbemidl.h>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileSystemWatcher>
#include <QMutex>
#include <QRegularExpression>
#include <QUrl>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QThread>
#include <QProcess>
#include <QTimer>
#include <QXmlStreamReader>
#include <atomic>
#include <cmath>
#include <thread>

using Qt::StringLiterals::operator""_s;

namespace {
struct Surface { platform::Layer layer; bool focusable = false; bool hasRegion = false; QRegion region; bool through = false; quint64 serial = 0; };
QHash<HWND, Surface> g_surfaces;
QMutex g_surfaceLock; // the mouse hook's thread reads them
bool g_restacking = false;
UINT WM_THROUGH = WM_APP + 71;
HWND g_messages = nullptr;
const wchar_t *PROP_LOCK = L"Astral.Lock";

// The lowest window of a lock screen that is up (it runs as its own program).
HWND lockWindow()
{
    static HWND found = nullptr;
    static ULONGLONG looked = 0;
    const ULONGLONG now = GetTickCount64();
    if (found && !IsWindow(found)) found = nullptr;
    if (now - looked > 40) {
        looked = now;
        found = nullptr;
        EnumWindows([](HWND h, LPARAM out) -> BOOL { if (GetPropW(h, PROP_LOCK) && IsWindowVisible(h)) *reinterpret_cast<HWND *>(out) = h; return TRUE; }, LPARAM(&found));
    }
    return found;
}

LRESULT CALLBACK surfaceProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    switch (m) {
    case WM_MOUSEACTIVATE: {
        QMutexLocker lock(&g_surfaceLock);
        if (!g_surfaces.value(h).focusable) return MA_NOACTIVATE;
        break;
    }
    case WM_WINDOWPOSCHANGING: {
        auto *p = reinterpret_cast<WINDOWPOS *>(l);
        QMutexLocker lock(&g_surfaceLock);
        const auto it = g_surfaces.constFind(h);
        if (it != g_surfaces.constEnd() && !g_restacking)
            p->flags |= SWP_NOZORDER; // focus doesn't raise a panel, and the desktop never comes forward
        if (it != g_surfaces.constEnd() && it->layer >= platform::Top && (g_restacking || (p->flags & SWP_SHOWWINDOW)))
            if (const HWND lock = lockWindow(); lock && lock != h) { // nothing shows over the lock, not even for a frame
                p->hwndInsertAfter = lock;
                p->flags &= ~UINT(SWP_NOZORDER);
            }
        break;
    }
    case WM_SYSCOMMAND: // nothing minimizes or closes a panel
        if ((w & 0xfff0) == SC_MINIMIZE || (w & 0xfff0) == SC_CLOSE) return 0;
        break;
    case WM_NCDESTROY: {
        RemoveWindowSubclass(h, surfaceProc, 1);
        QMutexLocker lock(&g_surfaceLock);
        g_surfaces.remove(h);
        break;
    }
    }
    return DefSubclassProc(h, m, w, l);
}

void setStyle(HWND h, LONG_PTR add, LONG_PTR drop)
{
    const LONG_PTR was = GetWindowLongPtrW(h, GWL_EXSTYLE), now = (was | add) & ~drop;
    if (was != now) SetWindowLongPtrW(h, GWL_EXSTYLE, now);
}

void restack()
{
    struct Low { HWND h; int layer; quint64 serial; };
    QList<Low> low;
    {
        QMutexLocker lock(&g_surfaceLock);
        for (auto it = g_surfaces.constBegin(); it != g_surfaces.constEnd(); ++it)
            if (it->layer <= platform::Bottom) low << Low{it.key(), int(it->layer), it->serial};
    }
    std::sort(low.begin(), low.end(), [](const Low &a, const Low &b) { return a.serial > b.serial; });
    g_restacking = true;
    for (int layer : {int(platform::Bottom), int(platform::Background)}) // the last one ends up lowest
        for (const auto &[h, l, serial] : low)
            if (l == layer) SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    g_restacking = false;
}
QString fromW(const wchar_t *s) { return QString::fromWCharArray(s); }
}

// ── Focus ───────────────────────────────────────────────────────────────────
// Windows only lets the program that got the last input take the foreground.
// The keyboard hook swallows the shell's shortcuts, so Windows never sees them
// as input to us; a harmless key-up of our own makes it so.
void forceForeground(HWND h)
{
    if (GetForegroundWindow() == h) return;
    if (SetForegroundWindow(h) && GetForegroundWindow() == h) return;
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = 0xE8; // unassigned
    in.ki.dwFlags = KEYEVENTF_KEYUP;
    in.ki.dwExtraInfo = 0x41535452;
    SendInput(1, &in, sizeof in);
    if (SetForegroundWindow(h) && GetForegroundWindow() == h) return;
    const DWORD me = GetCurrentThreadId(), other = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    if (other && other != me && AttachThreadInput(me, other, TRUE)) {
        BringWindowToTop(h);
        SetForegroundWindow(h);
        AttachThreadInput(me, other, FALSE);
    }
}
bool lockShowing() { return FindWindowW(L"AstralLockGuard", nullptr) != nullptr; }

// Called on every mouse move from the hook's thread: which surfaces should let
// the pointer through now?
void surfacesAt(POINT p)
{
    const bool pressed = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000;
    if (pressed) return; // a drag keeps what it started on
    QMutexLocker lock(&g_surfaceLock);
    for (auto it = g_surfaces.begin(); it != g_surfaces.end(); ++it) {
        if (!it->hasRegion) continue;
        bool in = false;
        if (!it->region.isEmpty()) {
            RECT r;
            if (GetWindowRect(it.key(), &r)) in = it->region.contains(QPoint(p.x - r.left, p.y - r.top));
        }
        if (in == it->through) {
            it->through = !in;
            PostMessageW(g_messages, WM_THROUGH, WPARAM(it.key()), !in);
        }
    }
}

namespace platform {
Bus *Bus::get() { static Bus b; return &b; }

double earlyScale(double wanted)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (wanted >= 0.5 && wanted <= 4) return wanted;
    const double w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    return qBound(0.75, std::round(qMin(w / 1600, h / 900) * 20) / 20, 4.0);
}

void setupSurface(QWindow *w, Layer layer, bool focusable, quint64 order)
{
    const HWND h = HWND(w->winId());
    bool fresh;
    {
        QMutexLocker lock(&g_surfaceLock);
        fresh = !g_surfaces.contains(h);
        Surface &s = g_surfaces[h];
        s.layer = layer;
        s.focusable = focusable;
    }
    if (fresh) {
        SetWindowSubclass(h, surfaceProc, 1, 0);
        // No DWM frame, shadow, rounding or slide-in: the shell draws its own.
        const DWM_WINDOW_CORNER_PREFERENCE square = DWMWCP_DONOTROUND;
        DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &square, sizeof square);
        const COLORREF none = DWMWA_COLOR_NONE;
        DwmSetWindowAttribute(h, DWMWA_BORDER_COLOR, &none, sizeof none);
        const BOOL yes = TRUE;
        DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &yes, sizeof yes);
        DwmSetWindowAttribute(h, DWMWA_EXCLUDED_FROM_PEEK, &yes, sizeof yes);
        // Layered from the start, so that letting the pointer through is only
        // a matter of one more flag.
        setStyle(h, WS_EX_LAYERED | WS_EX_TOOLWINDOW, WS_EX_APPWINDOW);
        SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);
    }
    setStyle(h, focusable ? 0 : WS_EX_NOACTIVATE, focusable ? WS_EX_NOACTIVATE : 0);
    if (order) {
        QMutexLocker lock(&g_surfaceLock);
        g_surfaces[h].serial = order;
    }
    if (fresh || order) setSurfaceLayer(w, layer);
}
void setSurfaceLayer(QWindow *w, Layer layer)
{
    const HWND h = HWND(w->winId());
    {
        QMutexLocker lock(&g_surfaceLock);
        if (g_surfaces.contains(h)) g_surfaces[h].layer = layer;
    }
    g_restacking = true;
    if (layer >= Top) {
        // It, then all that belong above it.
        QList<QPair<quint64, HWND>> over;
        {
            QMutexLocker lock(&g_surfaceLock);
            const auto place = [](const Surface &s) { return (quint64(s.layer) << 40) + s.serial; };
            const quint64 mine = place(g_surfaces.value(h));
            for (auto it = g_surfaces.constBegin(); it != g_surfaces.constEnd(); ++it)
                if (it->layer >= Top && place(*it) > mine && it.key() != h) over << qMakePair(place(*it), it.key());
        }
        std::sort(over.begin(), over.end());
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        for (const auto &[p, o] : over) SetWindowPos(o, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    } else {
        SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        QTimer::singleShot(0, qApp, &restack);
    }
    g_restacking = false;
}
void setInputRegion(QWindow *w, const QRegion *region)
{
    const HWND h = HWND(w->winId());
    const double k = w->devicePixelRatio();
    QRegion native;
    if (region)
        for (const QRect &r : *region)
            native += QRect(QPoint(std::floor(r.x() * k), std::floor(r.y() * k)), QPoint(std::ceil((r.x() + r.width()) * k) - 1, std::ceil((r.y() + r.height()) * k) - 1));
    bool open = false;
    {
        QMutexLocker lock(&g_surfaceLock);
        if (!g_surfaces.contains(h)) g_surfaces[h].layer = Top;
        Surface &s = g_surfaces[h];
        s.hasRegion = region != nullptr;
        s.region = native;
        if (!region && s.through) { s.through = false; open = true; }
    }
    if (open) setStyle(h, 0, WS_EX_TRANSPARENT);
    POINT p;
    if (region && GetCursorPos(&p)) surfacesAt(p);
}
void focusSurface(QWindow *w)
{
    const HWND h = HWND(w->winId());
    {
        QMutexLocker lock(&g_surfaceLock);
        if (g_surfaces.contains(h)) g_surfaces[h].focusable = true;
    }
    setStyle(h, 0, WS_EX_NOACTIVATE);
    forceForeground(h);
    w->requestActivate();
}
void forgetSurface(QWindow *w)
{
    if (!w->handle()) return;
    QMutexLocker lock(&g_surfaceLock);
    g_surfaces.remove(HWND(w->winId()));
}
void raiseLock(QWindow *w)
{
    g_restacking = true;
    SetPropW(HWND(w->winId()), PROP_LOCK, HANDLE(1));
    SetWindowPos(HWND(w->winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
    g_restacking = false;
}

// Top-layer surfaces give way to a fullscreen window, as on Hyprland.
void yieldTop(bool fullscreen)
{
    static bool was = false;
    if (was == fullscreen) return;
    was = fullscreen;
    QList<HWND> top, over;
    {
        QMutexLocker lock(&g_surfaceLock);
        for (auto it = g_surfaces.constBegin(); it != g_surfaces.constEnd(); ++it)
            if (it->layer >= Top) (it->layer == Top ? top : over) << it.key();
        const auto older = [](HWND a, HWND b) { return g_surfaces.value(a).serial < g_surfaces.value(b).serial; };
        std::sort(top.begin(), top.end(), older);
        std::sort(over.begin(), over.end(), older);
    }
    g_restacking = true;
    for (HWND h : top)
        SetWindowPos(h, fullscreen ? HWND_BOTTOM : HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    if (!fullscreen) for (HWND h : over) SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    g_restacking = false;
    if (fullscreen) restack();
}

// ── Pictures ────────────────────────────────────────────────────────────────
static QImage blit(int w, int h, const std::function<bool(HDC)> &draw)
{
    if (w <= 0 || h <= 0) return {};
    const HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *bits = nullptr;
    const HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    const HGDIOBJ old = SelectObject(dc, bmp);
    QImage img;
    if (bits && draw(dc)) {
        GdiFlush();
        img = QImage(static_cast<uchar *>(bits), w, h, w * 4, QImage::Format_RGB32).copy();
    }
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return img;
}
QImage grabScreen(const QRect &r)
{
    return blit(r.width(), r.height(), [&](HDC dc) {
        const HDC screen = GetDC(nullptr);
        const bool ok = BitBlt(dc, 0, 0, r.width(), r.height(), screen, r.x(), r.y(), SRCCOPY | CAPTUREBLT);
        ReleaseDC(nullptr, screen);
        return ok;
    });
}
QImage grabWindow(quintptr id)
{
    const HWND h = HWND(id);
    RECT outer, frame;
    if (!IsWindow(h) || IsIconic(h) || !GetWindowRect(h, &outer)) return {};
    const QImage img = blit(outer.right - outer.left, outer.bottom - outer.top, [&](HDC dc) { return PrintWindow(h, dc, 2 /* PW_RENDERFULLCONTENT */); });
    if (img.isNull() || FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof frame))) return img;
    // Without the invisible resize borders around it.
    const QRect inner(frame.left - outer.left, frame.top - outer.top, frame.right - frame.left, frame.bottom - frame.top);
    return inner.isValid() && img.rect().contains(inner) ? img.copy(inner) : img;
}
QImage appIcon(const QString &name, int size)
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    QImage img;
    IShellItemImageFactory *f = nullptr;
    const bool file = name.size() > 2 && name[1] == ':';
    const QString parse = file ? QDir::toNativeSeparators(name) : "shell:AppsFolder\\" + name;
    if (SUCCEEDED(SHCreateItemFromParsingName(LPCWSTR(parse.utf16()), nullptr, IID_PPV_ARGS(&f)))) {
        HBITMAP bmp = nullptr;
        if (SUCCEEDED(f->GetImage({size, size}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bmp))) {
            BITMAP info{};
            GetObjectW(bmp, sizeof info, &info);
            QImage raw(info.bmWidth, qAbs(info.bmHeight), QImage::Format_ARGB32_Premultiplied);
            BITMAPINFO bi{};
            bi.bmiHeader = {sizeof(BITMAPINFOHEADER), info.bmWidth, -qAbs(info.bmHeight), 1, 32, BI_RGB, 0, 0, 0, 0, 0};
            const HDC dc = GetDC(nullptr);
            GetDIBits(dc, bmp, 0, qAbs(info.bmHeight), raw.bits(), &bi, DIB_RGB_COLORS);
            ReleaseDC(nullptr, dc);
            DeleteObject(bmp);
            img = raw;
        }
        f->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return img.isNull() || img.width() == size ? img : img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

// ── Power ───────────────────────────────────────────────────────────────────
qint64 idleMs()
{
    LASTINPUTINFO i{sizeof i, 0};
    return GetLastInputInfo(&i) ? qint64(GetTickCount() - i.dwTime) : 0;
}
bool onlyOne(const QString &name, int waitMs)
{
    static HANDLE m = nullptr; // goes with the process, however it ends
    m = CreateMutexW(nullptr, FALSE, LPCWSTR(("Local\\" + name).utf16()));
    const DWORD r = m ? WaitForSingleObject(m, DWORD(waitMs)) : WAIT_FAILED;
    return r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;
}
QList<QWindow *> stacking(QList<QWindow *> windows)
{
    QList<HWND> z;
    EnumWindows([](HWND h, LPARAM l) -> BOOL { reinterpret_cast<QList<HWND> *>(l)->prepend(h); return TRUE; }, LPARAM(&z));
    windows.removeIf([](QWindow *w) { return !w->handle(); });
    std::sort(windows.begin(), windows.end(), [&](QWindow *a, QWindow *b) { return z.indexOf(HWND(a->winId())) < z.indexOf(HWND(b->winId())); });
    return windows;
}
bool clipboardPrivate()
{
    static const UINT no = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), may = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    if (IsClipboardFormatAvailable(no)) return true;
    if (!IsClipboardFormatAvailable(may) || !OpenClipboard(nullptr)) return false;
    bool keep = true;
    if (const HANDLE h = GetClipboardData(may))
        if (const auto *v = static_cast<const DWORD *>(GlobalLock(h))) { keep = *v != 0; GlobalUnlock(h); }
    CloseClipboard();
    return !keep;
}
QString userName()
{
    wchar_t b[257]; DWORD n = 257;
    return GetUserNameW(b, &n) ? fromW(b) : u"user"_s;
}
Battery battery()
{
    Battery b;
    SYSTEM_POWER_STATUS s;
    if (!GetSystemPowerStatus(&s) || s.BatteryFlag == 255 || (s.BatteryFlag & 128)) return b;
    b.present = true;
    b.level = s.BatteryLifePercent == 255 ? 1 : s.BatteryLifePercent / 100.0;
    const bool ac = s.ACLineStatus == 1;
    b.state = (s.BatteryFlag & 8) ? 1 : ac ? (b.level >= 0.95 ? 4 : 5) : 2;
    SYSTEM_BATTERY_STATE st{};
    if (CallNtPowerInformation(SystemBatteryState, nullptr, 0, &st, sizeof st) == 0 && st.BatteryPresent) {
        const LONG rate = LONG(st.Rate);
        b.rate = rate == LONG(0x80000000) ? 0 : qAbs(rate) / 1000.0;
        b.energy = st.RemainingCapacity / 1000.0;
        b.capacity = st.MaxCapacity / 1000.0;
        if (b.capacity > 0) b.level = qMin(1.0, b.energy / b.capacity);
        if (b.state == 2) b.toEmpty = st.EstimatedTime != ULONG(-1) ? st.EstimatedTime : b.rate > 0 ? qint64(b.energy / b.rate * 3600) : 0;
        if (b.state == 1 && b.rate > 0) b.toFull = qint64((b.capacity - b.energy) / b.rate * 3600);
    }
    return b;
}
// The power slider (its functions are exported but not in the headers).
static const GUID OVERLAYS[3] = {
    {0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}},
    {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}},
    {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}},
};
int powerProfile()
{
    using Fn = DWORD(WINAPI *)(GUID *);
    static const auto get = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(LoadLibraryW(L"powrprof.dll"), "PowerGetActualOverlayScheme")));
    GUID g{};
    if (!get || get(&g) != 0) return 1;
    return IsEqualGUID(g, OVERLAYS[0]) ? 0 : IsEqualGUID(g, OVERLAYS[2]) ? 2 : 1;
}
void setPowerProfile(int p)
{
    using Fn = DWORD(WINAPI *)(GUID);
    static const auto set = reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(LoadLibraryW(L"powrprof.dll"), "PowerSetActiveOverlayScheme")));
    if (set) set(OVERLAYS[qBound(0, p, 2)]);
}

// ── /proc and /sys ──────────────────────────────────────────────────────────
// Brightness and temperature come from WMI, which can take its time: a thread
// of its own keeps the last answers.
static std::atomic<int> g_brightness{-2}, g_wantBrightness{-1}, g_temp{0};
static void wmiLoop()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWbemLocator *loc = nullptr;
    IWbemServices *wmi = nullptr, *cimv = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&loc)))) {
        BSTR a = SysAllocString(L"ROOT\\WMI"), b = SysAllocString(L"ROOT\\CIMV2");
        loc->ConnectServer(a, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &wmi);
        loc->ConnectServer(b, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &cimv);
        SysFreeString(a); SysFreeString(b);
        for (IWbemServices *s : {wmi, cimv})
            if (s) CoSetProxyBlanket(s, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    }
    const BSTR lang = SysAllocString(L"WQL");
    const auto query = [&](IWbemServices *s, const wchar_t *q, const wchar_t *field, QString *path = nullptr) -> int {
        if (!s) return -1;
        int out = -1;
        IEnumWbemClassObject *e = nullptr;
        const BSTR qs = SysAllocString(q);
        if (SUCCEEDED(s->ExecQuery(lang, qs, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &e)) && e) {
            IWbemClassObject *o = nullptr; ULONG n = 0;
            while (e->Next(3000, 1, &o, &n) == S_OK && n) {
                VARIANT v; VariantInit(&v);
                if (SUCCEEDED(o->Get(field, 0, &v, nullptr, nullptr))) {
                    VARIANT i; VariantInit(&i);
                    if (SUCCEEDED(VariantChangeType(&i, &v, 0, VT_I4))) out = qMax(out, int(i.lVal));
                }
                VariantClear(&v);
                if (path && SUCCEEDED(o->Get(L"__PATH", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR) *path = fromW(v.bstrVal);
                VariantClear(&v);
                o->Release();
            }
            e->Release();
        }
        SysFreeString(qs);
        return out;
    };
    for (int round = 0;; ++round) {
        const int want = g_wantBrightness.exchange(-1);
        if (want >= 0 && wmi) {
            QString path;
            query(wmi, L"SELECT * FROM WmiMonitorBrightnessMethods", L"Active", &path);
            const BSTR cls = SysAllocString(L"WmiMonitorBrightnessMethods"), fn = SysAllocString(L"WmiSetBrightness"), obj = SysAllocString(LPCWSTR(path.utf16()));
            IWbemClassObject *c = nullptr, *in = nullptr, *args = nullptr;
            if (!path.isEmpty() && SUCCEEDED(wmi->GetObject(cls, 0, nullptr, &c, nullptr)) && SUCCEEDED(c->GetMethod(fn, 0, &in, nullptr)) && in && SUCCEEDED(in->SpawnInstance(0, &args))) {
                VARIANT v; VariantInit(&v);
                v.vt = VT_I4; v.lVal = 0;
                args->Put(L"Timeout", 0, &v, 0);
                v.vt = VT_UI1; v.bVal = BYTE(want);
                args->Put(L"Brightness", 0, &v, 0);
                wmi->ExecMethod(obj, fn, 0, nullptr, args, nullptr, nullptr);
                g_brightness = want;
            }
            for (IUnknown *u : {static_cast<IUnknown *>(c), static_cast<IUnknown *>(in), static_cast<IUnknown *>(args)}) if (u) u->Release();
            SysFreeString(cls); SysFreeString(fn); SysFreeString(obj);
        } else {
            if (round % 5 == 0) g_brightness = query(wmi, L"SELECT CurrentBrightness FROM WmiMonitorBrightness", L"CurrentBrightness");
            if (round % 15 == 0) {
                const int k = query(cimv, L"SELECT Temperature FROM Win32_PerfFormattedData_Counters_ThermalZoneInformation", L"Temperature");
                if (k > 273) g_temp = (k - 273) * 1000;
            }
        }
        for (int i = 0; i < 10 && g_wantBrightness < 0; ++i) Sleep(20);
    }
}
void setBrightness(int percent) { g_wantBrightness = qBound(1, percent, 100); g_brightness = qBound(1, percent, 100); }

bool virtualFile(const QString &path, QByteArray *out)
{
    if (path == "/proc/stat") {
        FILETIME i, k, u;
        if (!GetSystemTimes(&i, &k, &u)) return false;
        const auto t = [](const FILETIME &f) { return ((quint64(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 100000; };
        *out = "cpu  " + QByteArray::number(t(u)) + " 0 " + QByteArray::number(t(k) - t(i)) + " " + QByteArray::number(t(i)) + " 0 0 0 0 0 0\n";
        return true;
    }
    if (path == "/proc/meminfo") {
        MEMORYSTATUSEX m{};
        m.dwLength = sizeof m;
        if (!GlobalMemoryStatusEx(&m)) return false;
        const auto line = [](const char *n, quint64 b) { return QByteArray(n) + ":  " + QByteArray::number(b / 1024) + " kB\n"; };
        *out = line("MemTotal", m.ullTotalPhys) + line("MemFree", m.ullAvailPhys) + line("MemAvailable", m.ullAvailPhys) + line("Buffers", 0) + line("Cached", 0)
            + line("SwapTotal", m.ullTotalPageFile > m.ullTotalPhys ? m.ullTotalPageFile - m.ullTotalPhys : 0) + line("SwapFree", m.ullAvailPageFile > m.ullAvailPhys ? m.ullAvailPageFile - m.ullAvailPhys : 0);
        return true;
    }
    if (path == "/proc/uptime") {
        *out = QByteArray::number(GetTickCount64() / 1000.0, 'f', 2) + " 0.00\n";
        return true;
    }
    if (path == "/proc/net/dev") {
        *out = "Inter-|   Receive                                                |  Transmit\n face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n";
        for (const NetName &n : netNames())
            *out += "  " + QByteArray::fromStdString(n.name) + ": " + QByteArray::number(quint64(n.rx)) + " 0 0 0 0 0 0 0 " + QByteArray::number(quint64(n.tx)) + " 0 0 0 0 0 0 0\n";
        return true;
    }
    if (path == "/etc/hostname") {
        wchar_t b[256]; DWORD n = 256;
        GetComputerNameExW(ComputerNameDnsHostname, b, &n);
        *out = fromW(b).toUtf8() + "\n";
        return true;
    }
    if (path.startsWith("/sys/class/backlight/")) {
        for (int i = 0; i < 100 && g_brightness == -2; ++i) Sleep(20); // not asked yet: WMI answers in a moment
        if (g_brightness < 0) return false;
        *out = (path.endsWith("max_brightness") ? QByteArray("100") : QByteArray::number(g_brightness.load())) + "\n";
        return true;
    }
    if (path.startsWith("/sys/class/hwmon/")) {
        *out = QByteArray::number(g_temp.load()) + "\n";
        return true;
    }
    if (path.contains("capslock")) {
        *out = (GetKeyState(VK_CAPITAL) & 1) ? "1\n" : "0\n";
        return true;
    }
    return false;
}

// ── Apps ────────────────────────────────────────────────────────────────────
static QList<AppInfo> g_apps;
static QMutex g_appsLock;
static QList<AppInfo> scanApps()
{
    QList<AppInfo> out;
    IShellItem *folder = nullptr;
    if (FAILED(SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, IID_PPV_ARGS(&folder)))) return out;
    IEnumShellItems *e = nullptr;
    folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&e));
    folder->Release();
    IShellItem *item = nullptr;
    QSet<QString> seen;
    while (e && e->Next(1, &item, nullptr) == S_OK) {
        AppInfo a;
        PWSTR s = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &s))) { a.name = fromW(s); CoTaskMemFree(s); }
        if (SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &s))) { a.id = fromW(s); CoTaskMemFree(s); }
        IShellItem2 *i2 = nullptr;
        if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&i2)))) {
            const PROPERTYKEY target = {{0xb9b4b3fc, 0x2b51, 0x4a42, {0xb5, 0xd8, 0x32, 0x41, 0x46, 0xaf, 0xcf, 0x25}}, 2}; // System.Link.TargetParsingPath
            if (SUCCEEDED(i2->GetString(target, &s)) && s) { a.target = fromW(s); CoTaskMemFree(s); }
            i2->Release();
        }
        item->Release();
        a.cls = QFileInfo(QDir::fromNativeSeparators(a.target)).completeBaseName();
        static const QRegularExpression junk(R"(^(uninstall|remove|help|documentation|release notes|read ?me|website|.* (help|website|documentation|manual|uninstaller|read ?me|release notes)$)|^uninstall |://|\.(txt|url|html?|chm|pdf)$)", QRegularExpression::CaseInsensitiveOption);
        if (a.name.isEmpty() || a.id.isEmpty() || seen.contains(a.name) || junk.match(a.name).hasMatch() || junk.match(a.target).hasMatch() || a.id.startsWith("http")) continue;
        seen << a.name;
        out << a;
    }
    if (e) e->Release();
    if (out.isEmpty()) // the Apps folder isn't answering: the start menu's shortcuts themselves
        for (const char *root : {"APPDATA", "ProgramData"}) {
            QDirIterator it(QDir::fromNativeSeparators(qEnvironmentVariable(root)) + "/Microsoft/Windows/Start Menu/Programs", {"*.lnk"}, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                AppInfo a;
                a.id = it.next();
                a.name = it.fileInfo().completeBaseName();
                a.target = QFileInfo(a.id).symLinkTarget();
                a.cls = QFileInfo(a.target).completeBaseName();
                if (seen.contains(a.name) || a.name.startsWith("uninstall", Qt::CaseInsensitive)) continue;
                seen << a.name;
                out << a;
            }
        }
    std::sort(out.begin(), out.end(), [](const AppInfo &x, const AppInfo &y) { return x.name.localeAwareCompare(y.name) < 0; });
    return out;
}
static void appsThread()
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const QList<AppInfo> l = scanApps();
    CoUninitialize();
    bool diff;
    {
        QMutexLocker lock(&g_appsLock);
        diff = l.size() != g_apps.size();
        for (int i = 0; !diff && i < l.size(); ++i) diff = l[i].id != g_apps[i].id;
        g_apps = l;
    }
    if (diff) QMetaObject::invokeMethod(Bus::get(), &Bus::appsChanged, Qt::QueuedConnection);
}
QList<AppInfo> installedApps() { QMutexLocker lock(&g_appsLock); return g_apps; }
void launchApp(const QString &id)
{
    // Explorer starts it, so it isn't our child and gets a clean environment.
    const QString what = QFileInfo(id).isAbsolute() ? QDir::toNativeSeparators(id) : "shell:AppsFolder\\" + id;
    std::thread([what] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        AllowSetForegroundWindow(ASFW_ANY);
        if (INT_PTR(ShellExecuteW(nullptr, L"open", LPCWSTR(what.utf16()), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            qWarning() << "couldn't start" << what;
        CoUninitialize();
    }).detach();
}

// ── Other programs' notifications ───────────────────────────────────────────
// Windows keeps every toast in a small database; new rows are shown by the
// shell instead of Windows' own banner.
namespace {
class Toasts : public QObject {
public:
    Toasts()
    {
        m_file = qEnvironmentVariable("LOCALAPPDATA") + "\\Microsoft\\Windows\\Notifications\\wpndatabase.db";
        connect(&m_timer, &QTimer::timeout, this, &Toasts::poll);
        m_timer.start(900);
    }
    void poll()
    {
        if (!m_db.isOpen()) {
            if (!QFile::exists(m_file)) return;
            m_db = QSqlDatabase::addDatabase("QSQLITE", "toasts");
            m_db.setDatabaseName(m_file);
            m_db.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=50");
            if (!m_db.open()) { m_timer.setInterval(30000); return; }
            m_timer.setInterval(900);
        }
        QSqlQuery q(m_db);
        if (q.exec("PRAGMA data_version") && q.next()) {
            const int v = q.value(0).toInt();
            if (v == m_version) return;
            m_version = v;
        }
        if (m_last < 0) { // what was there before the shell isn't news
            if (q.exec("SELECT COALESCE(MAX(Id), 0) FROM Notification") && q.next()) m_last = q.value(0).toLongLong();
            return;
        }
        q.prepare("SELECT n.Id, n.Payload, h.PrimaryId FROM Notification n JOIN NotificationHandler h ON h.RecordId = n.HandlerId WHERE n.Type = 'toast' AND n.Id > ? ORDER BY n.Id LIMIT 12");
        q.addBindValue(m_last);
        if (!q.exec()) return;
        while (q.next()) {
            m_last = qMax(m_last, q.value(0).toLongLong());
            show(q.value(1).toByteArray(), q.value(2).toString());
        }
    }
    static void show(const QByteArray &xml, const QString &app)
    {
        QStringList text;
        QString image;
        bool inVisual = false;
        QXmlStreamReader x(xml);
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement()) {
                if (x.name() == u"visual") inVisual = true;
                else if (inVisual && x.name() == u"text" && x.attributes().value("placement") != u"attribution") text << x.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                else if (inVisual && x.name() == u"image" && image.isEmpty() && x.attributes().value("placement") != u"hero") image = x.attributes().value("src").toString();
            } else if (x.isEndElement() && x.name() == u"visual") {
                inVisual = false;
            }
        }
        text.removeAll(QString());
        if (text.isEmpty()) return;
        QString name = app.section('!', 0, 0).section('_', 0, 0).section('.', -1);
        for (const AppInfo &a : installedApps())
            if (!a.id.compare(app, Qt::CaseInsensitive)) { name = a.name; break; }
        QVariantMap m{{"app", name}, {"summary", text.takeFirst()}, {"body", text.join('\n')}, {"icon", "app:" + app}, {"hints", QVariantMap{{"desktop-entry", app}}}};
        if (image.startsWith("file:///")) m["image"] = paths::toNative(QUrl::fromPercentEncoding(image.toUtf8()));
        else if (image.size() > 2 && image[1] == ':') m["image"] = image;
        emit Bus::get()->toast(m);
    }
private:
    QTimer m_timer; QSqlDatabase m_db; QString m_file; qint64 m_last = -1; int m_version = -1;
};
// Focus assist to "priority only" keeps Windows' banners away; the setting
// has no public API, only the state name the Settings app itself writes.
void ownBanners(bool ours)
{
    struct Name { ULONG d[2]; } quiet = {{0xA3BF1C75, 0x0D83063E}};
    using Update = LONG(NTAPI *)(const Name *, const void *, ULONG, const GUID *, const void *, ULONG, ULONG);
    using Query = LONG(NTAPI *)(const Name *, const GUID *, const void *, ULONG *, void *, ULONG *);
    const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    const auto update = reinterpret_cast<Update>(reinterpret_cast<void *>(GetProcAddress(nt, "NtUpdateWnfStateData")));
    const auto query = reinterpret_cast<Query>(reinterpret_cast<void *>(GetProcAddress(nt, "NtQueryWnfStateData")));
    static ULONG before = 0;
    if (!update || !query) return;
    ULONG value = 0, size = sizeof value, stamp = 0;
    if (ours && query(&quiet, nullptr, nullptr, &stamp, &value, &size) == 0) before = value;
    value = ours ? 1 : before;
    update(&quiet, &value, sizeof value, nullptr, nullptr, 0, 0);
}

// ── Explorer's own bar ──────────────────────────────────────────────────────
QList<HWND> explorerBars()
{
    QList<HWND> l;
    for (const wchar_t *cls : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, cls, nullptr));) {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid != GetCurrentProcessId()) l << h;
        }
    return l;
}
void showExplorerBar(bool show)
{
    static bool changed = false; static UINT_PTR was = 0;
    const auto bars = explorerBars();
    for (HWND h : bars) {
        APPBARDATA d{};
        d.cbSize = sizeof d;
        d.hWnd = h;
        if (!show && !changed) { was = SHAppBarMessage(ABM_GETSTATE, &d); changed = true; d.lParam = ABS_AUTOHIDE; SHAppBarMessage(ABM_SETSTATE, &d); }
        if (show && changed) { d.lParam = LPARAM(was); SHAppBarMessage(ABM_SETSTATE, &d); changed = false; }
        if (IsWindowVisible(h) != BOOL(show)) ShowWindow(h, show ? SW_SHOWNA : SW_HIDE);
    }
}
LRESULT CALLBACK messageProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_THROUGH) {
        const HWND s = HWND(w);
        if (IsWindow(s)) setStyle(s, l ? WS_EX_TRANSPARENT : 0, l ? 0 : WS_EX_TRANSPARENT);
        return 0;
    }
    if (m == WM_POWERBROADCAST) emit Bus::get()->powerChanged();
    if (m == WM_WTSSESSION_CHANGE) {
        if (w == WTS_SESSION_LOCK) emit Bus::get()->sessionLocked();
        if (w == WTS_SESSION_UNLOCK) emit Bus::get()->sessionUnlocked();
    }
    if (m == WM_ENDSESSION && w) platform::shutdownCleanup();
    return DefWindowProcW(h, m, w, l);
}
}

void makeMessageWindow()
{
    if (g_messages) return;
    WNDCLASSW c{};
    c.lpfnWndProc = messageProc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"AstralMessages";
    RegisterClassW(&c);
    g_messages = CreateWindowExW(WS_EX_TOOLWINDOW, c.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, c.hInstance, nullptr);
    watchSession(g_messages);
}

void startup()
{
    makeMessageWindow();
    SystemParametersInfoW(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, nullptr, 0);
    startGuard();
    std::thread(wmiLoop).detach();
    std::thread(appsThread).detach();
    startAudio();
    startWinRt();
    startTray();
    if (!qEnvironmentVariableIsSet("ASTRAL_KEEP_TASKBAR")) {
        showExplorerBar(false);
        // Explorer brings its bar back now and then (a restart, a new monitor).
        auto *t = new QTimer(qApp);
        QObject::connect(t, &QTimer::timeout, [] { showExplorerBar(false); });
        t->start(1000);
    }
    // An update of VS Code drops the stylesheet's link: put it back.
    QTimer::singleShot(15000, qApp, [] {
        const QString own = QCoreApplication::applicationDirPath();
        if (QFile::exists(own + "/vscode.py")) QProcess::startDetached(own + "/python/pythonw.exe", {own + "/vscode.py", "link", "--quiet"});
    });
    new Toasts;
    ownBanners(true);
    // New programs in the start menu.
    auto *fs = new QFileSystemWatcher(qApp);
    for (const QString &root : {qEnvironmentVariable("APPDATA") + "/Microsoft/Windows/Start Menu/Programs", qEnvironmentVariable("ProgramData") + "/Microsoft/Windows/Start Menu/Programs"}) {
        if (!QDir(root).exists()) continue;
        fs->addPath(root);
        QDirIterator it(root, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) fs->addPath(it.next());
    }
    auto *again = new QTimer(qApp);
    again->setSingleShot(true);
    again->setInterval(3000);
    QObject::connect(fs, &QFileSystemWatcher::directoryChanged, again, qOverload<>(&QTimer::start));
    QObject::connect(again, &QTimer::timeout, [] { std::thread(appsThread).detach(); });
    auto *slow = new QTimer(qApp); // store apps don't touch those folders
    QObject::connect(slow, &QTimer::timeout, [] { std::thread(appsThread).detach(); });
    slow->start(600000);
}
void shutdownCleanup()
{
    static bool done = false;
    if (done) return;
    done = true;
    stopTray();
    if (!qEnvironmentVariableIsSet("ASTRAL_KEEP_TASKBAR")) showExplorerBar(true);
    ownBanners(false);
    markClean();
}
}
