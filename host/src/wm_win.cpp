// The window manager's hands on Windows: finds the programs' windows, moves
// them, draws their borders and shadows, and listens to keyboard and pointer.
#include "win.h"
#include "wm.h"
#include "paths.h"
#include "platform.h"
#include <dwmapi.h>
#include <hidsdi.h>
#include <magnification.h>
#include <shlobj.h>
#include <shellscalingapi.h>
#include <appmodel.h>
#include <QCoreApplication>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QPainter>
#include <QSet>
#include <QThread>
// MinGW has no import library for it.
template <typename F, typename... A> static BOOL mag(const char *name, A... a)
{
    static const HMODULE dll = LoadLibraryExW(L"magnification.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto f = dll ? reinterpret_cast<F>(reinterpret_cast<void *>(GetProcAddress(dll, name))) : nullptr;
    return f && f(a...);
}
static BOOL MagInitialize() { return mag<BOOL(WINAPI *)()>("MagInitialize"); }
static BOOL MagUninitialize() { return mag<BOOL(WINAPI *)()>("MagUninitialize"); }
static BOOL MagSetFullscreenColorEffect(MAGCOLOREFFECT *e) { return mag<BOOL(WINAPI *)(MAGCOLOREFFECT *)>("MagSetFullscreenColorEffect", e); }
#include <atomic>
#include <cmath>
#include <thread>

void allowWinL(bool allow);
void restoreWindows();
void surfacesAt(POINT p);

static constexpr ULONG_PTR OURS = 0x41535452; // marks input we made ourselves

namespace {
struct Options {
    bool regionCorners = true, stripTitlebars = true, screenEffect = true, opacity = true;
    QSet<QString> keepTitlebar, ignore, floating;
} g_opt;

struct Managed {
    HWND h = nullptr;
    QString cls;
    RECT original{}, margin{};      // where it was; the invisible edges around it
    bool zoomed = false, stripped = false, layeredByUs = false, visible = true, placed = false, appFull = false;
    QRect wanted;                   // native, the part one sees
    QSize shaped; double shapedRadius = -1;
    double alpha = 1; qint64 opaqueSince = 0;
    int fights = 0;                 // times it moved itself back
    HWND ring = nullptr; Decoration look; QSize ringSize;
};

// ── Input, on its own thread ────────────────────────────────────────────────
struct Input {
    QMutex lock;
    QList<HotKey> keys;
    QSet<quintptr> windows;
    std::atomic<bool> dragging{false}, moveQueued{false};
    bool super = false, clean = false, replayed = false, locked = false;
    uint superKey = VK_LWIN;
    ULONGLONG lockChecked = 0;
    QSet<uint> down;                // swallowed keys still held
    int swallowUp = 0;              // mouse button whose release is ours
    HHOOK kb = nullptr, mouse = nullptr;
    std::thread thread; DWORD id = 0;
} g_in;

class WinWm;
WinWm *g_wm = nullptr;

qint64 nowMs() { return qint64(GetTickCount64()); }
uint heldMods()
{
    const auto held = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    return (g_in.super ? 1 : 0) | (held(VK_MENU) ? 2 : 0) | (held(VK_CONTROL) ? 4 : 0) | (held(VK_SHIFT) ? 8 : 0);
}
void inject(std::initializer_list<std::pair<WORD, bool>> keys)
{
    std::vector<INPUT> in;
    for (const auto &[vk, down] : keys) {
        INPUT i{};
        i.type = INPUT_KEYBOARD;
        i.ki.wVk = vk;
        i.ki.wScan = WORD(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        i.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (vk == VK_LWIN || vk == VK_RWIN || (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE ? KEYEVENTF_EXTENDEDKEY : 0);
        i.ki.dwExtraInfo = OURS;
        in.push_back(i);
    }
    SendInput(UINT(in.size()), in.data(), sizeof(INPUT));
}
void fire(int id);
void queueMove(POINT p);
void dragStart(quintptr h, bool resize, POINT p);
void dragEnd();

// Windows' shortcuts to a part of its interface the shell stands in for: the
// start menu, search, widgets, quick settings, task view, snapping, virtual
// desktops, the taskbar's buttons. Not listed, so they still work: Super+H
// (dictation), K (cast), G (game bar), U (accessibility), plus and minus…
bool windowsPanel(uint vk, uint mods)
{
    if (mods & 1) {
        if ((vk >= '0' && vk <= '9') || (vk >= VK_LEFT && vk <= VK_DOWN) || vk == VK_F4) return true;
        static const QSet<uint> keys = {'A', 'B', 'C', 'D', 'J', 'M', 'N', 'Q', 'S', 'T', 'W', 'X', 'Z', VK_TAB, VK_HOME, VK_OEM_COMMA, VK_F23};
        return keys.contains(vk);
    }
    return vk == VK_TAB && (mods & 2); // Alt+Shift+Tab, Ctrl+Alt+Tab
}
LRESULT CALLBACK keyHook(int code, WPARAM w, LPARAM l)
{
    if (code != HC_ACTION) return CallNextHookEx(nullptr, code, w, l);
    const auto *k = reinterpret_cast<const KBDLLHOOKSTRUCT *>(l);
    if (k->dwExtraInfo == OURS) return CallNextHookEx(nullptr, code, w, l);
    if (GetTickCount64() - g_in.lockChecked > 250) { g_in.lockChecked = GetTickCount64(); g_in.locked = lockShowing(); }
    if (g_in.locked) { g_in.super = false; g_in.down.clear(); return CallNextHookEx(nullptr, code, w, l); }
    const bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
    const uint vk = k->vkCode;
    QMutexLocker lock(&g_in.lock);

    if (vk == VK_LWIN || vk == VK_RWIN) {
        if (down) {
            if (!g_in.super) { g_in.super = g_in.clean = true; g_in.replayed = false; g_in.superKey = vk; }
            return 1;
        }
        g_in.super = false;
        if (g_in.replayed) { g_in.replayed = false; inject({{WORD(g_in.superKey), false}}); return 1; }
        if (g_in.clean)
            for (const HotKey &h : std::as_const(g_in.keys))
                if (h.tap) { fire(h.id); break; }
        return 1;
    }
    const bool modifier = vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || (vk >= VK_LSHIFT && vk <= VK_RMENU);
    if (down) g_in.clean = false;
    if (modifier) return CallNextHookEx(nullptr, code, w, l);

    const uint mods = heldMods();
    if (!down) {
        for (const HotKey &h : std::as_const(g_in.keys))
            if (h.release && !h.tap && h.vk == vk && h.mods == mods) fire(h.id);
        return g_in.down.remove(vk) ? 1 : CallNextHookEx(nullptr, code, w, l);
    }
    for (const HotKey &h : std::as_const(g_in.keys)) {
        if (h.release || h.mouse || h.vk != vk || h.mods != mods) continue;
        const bool again = g_in.down.contains(vk);
        if (!again || h.repeat) fire(h.id);
        if (!h.consume) return CallNextHookEx(nullptr, code, w, l);
        g_in.down.insert(vk);
        // The program saw Alt go down and would take its release for a tap
        // that opens its menu; anything in between prevents that.
        if (!again && (mods & 2)) inject({{0xE8, true}, {0xE8, false}});
        return 1;
    }
    if (platform::windowsUiHidden()) {
        if (vk == VK_ESCAPE && mods == 4) { // Ctrl+Esc is the start menu too
            for (const HotKey &h : std::as_const(g_in.keys))
                if (h.tap && !g_in.down.contains(vk)) { fire(h.id); break; }
            g_in.down.insert(vk);
            return 1;
        }
        if (windowsPanel(vk, mods)) { g_in.down.insert(vk); return 1; }
    }
    if (g_in.super && !g_in.replayed) {
        // Not one of ours: hand Windows the Super it hasn't seen, so its own
        // shortcuts (Win+P, Win+V…) keep working.
        g_in.replayed = true;
        inject({{WORD(g_in.superKey), true}, {WORD(vk), true}});
        return 1;
    }
    return CallNextHookEx(nullptr, code, w, l);
}
HWND rootAt(POINT p)
{
    const HWND h = WindowFromPoint(p);
    return h ? GetAncestor(h, GA_ROOT) : nullptr;
}
LRESULT CALLBACK mouseHook(int code, WPARAM w, LPARAM l)
{
    if (code != HC_ACTION) return CallNextHookEx(nullptr, code, w, l);
    const auto *m = reinterpret_cast<const MSLLHOOKSTRUCT *>(l);
    if (w == WM_MOUSEMOVE) {
        surfacesAt(m->pt);
        if (!g_in.moveQueued.exchange(true)) queueMove(m->pt);
        return CallNextHookEx(nullptr, code, w, l);
    }
    if (g_in.swallowUp && ((w == WM_LBUTTONUP && g_in.swallowUp == 3) || (w == WM_RBUTTONUP && g_in.swallowUp == 4))) {
        g_in.swallowUp = 0;
        g_in.dragging = false;
        dragEnd();
        return 1;
    }
    QMutexLocker lock(&g_in.lock);
    const int kind = w == WM_LBUTTONDOWN ? 3 : w == WM_RBUTTONDOWN ? 4 : w == WM_MOUSEWHEEL ? (short(HIWORD(m->mouseData)) < 0 ? 1 : 2) : 0;
    if (!kind || !g_in.super) return CallNextHookEx(nullptr, code, w, l);
    const uint mods = heldMods();
    for (const HotKey &h : std::as_const(g_in.keys)) {
        if (h.mouse != kind || h.mods != mods) continue;
        g_in.clean = false;
        if (kind <= 2) { fire(h.id); return 1; }
        const HWND target = rootAt(m->pt);
        if (!g_in.windows.contains(quintptr(target))) return CallNextHookEx(nullptr, code, w, l);
        g_in.swallowUp = kind;
        g_in.dragging = true;
        dragStart(quintptr(target), kind == 4, m->pt);
        return 1;
    }
    return CallNextHookEx(nullptr, code, w, l);
}

// ── Colours ─────────────────────────────────────────────────────────────────
struct Lab { double l, a, b, alpha; };
Lab toLab(const QColor &c)
{
    const auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    const double r = lin(c.redF()), g = lin(c.greenF()), b = lin(c.blueF());
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b), m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b), s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return {l * 0.2104542553 + m * 0.7936177850 - s * 0.0040720468, l * 1.9779984951 - m * 2.4285922050 + s * 0.4505937099, l * 0.0259040371 + m * 0.7827717662 - s * 0.8086757660, c.alphaF()};
}
QRgb fromLab(const Lab &c)
{
    const double l = std::pow(c.l + c.a * 0.3963377774 + c.b * 0.2158037573, 3), m = std::pow(c.l - c.a * 0.1055613458 - c.b * 0.0638541728, 3), s = std::pow(c.l - c.a * 0.0894841775 - c.b * 1.2914855480, 3);
    const auto gam = [](double v) { v = qBound(0.0, v, 1.0); return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; };
    return qRgba(qRound(gam(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s) * 255), qRound(gam(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s) * 255), qRound(gam(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s) * 255), qRound(c.alpha * 255));
}
// A top-down 32-bit bitmap both GDI and QImage can use.
struct Canvas {
    HDC dc = CreateCompatibleDC(nullptr); HBITMAP bmp = nullptr; HGDIOBJ old = nullptr; QImage img;
    Canvas(int w, int h)
    {
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        void *bits = nullptr;
        bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); // zeroed
        old = SelectObject(dc, bmp);
        if (bits) img = QImage(static_cast<uchar *>(bits), w, h, w * 4, QImage::Format_ARGB32_Premultiplied);
    }
    ~Canvas() { SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc); }
    void show(HWND h, QPoint at)
    {
        POINT p{at.x(), at.y()}, zero{0, 0};
        SIZE s{img.width(), img.height()};
        BLENDFUNCTION f{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(h, nullptr, &p, &s, dc, &zero, 0, &f, ULW_ALPHA);
    }
};
HWND overlayWindow(const wchar_t *title)
{
    static const bool once = [] {
        WNDCLASSW c{};
        c.lpfnWndProc = DefWindowProcW;
        c.hInstance = GetModuleHandleW(nullptr);
        c.lpszClassName = L"AstralOverlay";
        return RegisterClassW(&c) != 0;
    }();
    Q_UNUSED(once);
    return CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"AstralOverlay", title, WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

QString readable(HKL kl)
{
    wchar_t locale[LOCALE_NAME_MAX_LENGTH], lang[80] = L"", country[80] = L"";
    LCIDToLocaleName(MAKELCID(LOWORD(kl), SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0);
    GetLocaleInfoEx(locale, LOCALE_SENGLISHLANGUAGENAME, lang, 80);
    GetLocaleInfoEx(locale, LOCALE_SISO3166CTRYNAME, country, 80);
    return QString::fromWCharArray(lang) + " (" + QString::fromWCharArray(country) + ")";
}

// ── The backend ─────────────────────────────────────────────────────────────
class WinWm : public NativeWm {
public:
    using NativeWm::NativeWm;
    ~WinWm() override { g_wm = nullptr; }

    void start() override
    {
        g_wm = this;
        readOptions();
        allowWinL(false);
        const DWORD own = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
        const auto listen = [&](DWORD from, DWORD to, DWORD flags) { m_hooks << SetWinEventHook(from, to, nullptr, &WinWm::event, 0, 0, flags); };
        listen(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, WINEVENT_OUTOFCONTEXT);
        listen(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, own);
        listen(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, own);
        listen(EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, own);
        listen(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE, own);
        listen(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_NAMECHANGE, own);
        listen(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, own);
        EnumWindows([](HWND h, LPARAM self) -> BOOL { reinterpret_cast<WinWm *>(self)->consider(h); return TRUE; }, LPARAM(this));
        m_started = true;
        g_in.thread = std::thread([] {
            g_in.id = GetCurrentThreadId();
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            g_in.kb = SetWindowsHookExW(WH_KEYBOARD_LL, keyHook, GetModuleHandleW(nullptr), 0);
            g_in.mouse = SetWindowsHookExW(WH_MOUSE_LL, mouseHook, GetModuleHandleW(nullptr), 0);
            MSG m;
            while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
            UnhookWindowsHookEx(g_in.kb);
            UnhookWindowsHookEx(g_in.mouse);
        });
        connect(&m_poll, &QTimer::timeout, this, &WinWm::poll);
        m_poll.start(500);
        touchpad();
        connect(platform::Bus::get(), &platform::Bus::sessionUnlocked, this, [] { g_in.super = false; allowWinL(false); });
        QTimer::singleShot(0, this, [this] { emit focused(quintptr(GetForegroundWindow())); });
    }
    void stop() override
    {
        m_poll.stop();
        for (HWINEVENTHOOK h : std::as_const(m_hooks)) UnhookWinEvent(h);
        m_hooks.clear();
        PostThreadMessageW(g_in.id, WM_QUIT, 0, 0);
        if (g_in.thread.joinable()) g_in.thread.join();
        for (Managed *m : std::as_const(m_all)) release(m, true);
        m_all.clear();
        restoreWindows();
        for (HWND h : std::as_const(m_vignettes)) DestroyWindow(h);
        m_vignettes.clear();
        if (m_magnifier) {
            MAGCOLOREFFECT id{{{1, 0, 0, 0, 0}, {0, 1, 0, 0, 0}, {0, 0, 1, 0, 0}, {0, 0, 0, 1, 0}, {0, 0, 0, 0, 1}}};
            MagSetFullscreenColorEffect(&id);
            MagUninitialize();
        }
        allowWinL(true);
    }

    // ── Coordinates: the shell's logical ones and the screen's ──────────────
    static ShellScreen *screenAt(const QPointF &p)
    {
        const auto all = ShellScreen::all();
        for (ShellScreen *s : all)
            if (s->screen && QRectF(s->screen->geometry()).contains(p)) return s;
        return all.value(0);
    }
    static QPoint native(const QPointF &p)
    {
        const ShellScreen *s = screenAt(p);
        if (!s || !s->screen) return p.toPoint();
        const QPoint o = s->nativeGeometry().topLeft();
        return {o.x() + qRound((p.x() - s->x()) * s->dpr()), o.y() + qRound((p.y() - s->y()) * s->dpr())};
    }
    static QRect native(const QRectF &r)
    {
        const ShellScreen *s = screenAt(r.center());
        const double k = s ? s->dpr() : 1;
        const QPoint o = s ? s->nativeGeometry().topLeft() : QPoint();
        const QPoint l = s ? QPoint(s->x(), s->y()) : QPoint();
        return {o.x() + qRound((r.x() - l.x()) * k), o.y() + qRound((r.y() - l.y()) * k), qRound(r.width() * k), qRound(r.height() * k)};
    }
    static QPointF logical(const QPoint &p)
    {
        const auto all = ShellScreen::all();
        for (ShellScreen *s : all)
            if (s->nativeGeometry().contains(p)) return QPointF(s->x(), s->y()) + QPointF(p - s->nativeGeometry().topLeft()) / s->dpr();
        ShellScreen *s = all.value(0);
        return s ? QPointF(s->x(), s->y()) + QPointF(p - s->nativeGeometry().topLeft()) / s->dpr() : QPointF(p);
    }
    static QRectF logical(const QRect &r)
    {
        ShellScreen *s = screenAt(logical(r.center()));
        return {logical(r.topLeft()), QSizeF(r.size()) / (s ? s->dpr() : 1)};
    }

    // ── Which windows ───────────────────────────────────────────────────────
    static QString className(HWND h) { wchar_t b[256]; return QString::fromWCharArray(b, GetClassNameW(h, b, 256)); }
    static QString titleOf(HWND h) { wchar_t b[512]; return QString::fromWCharArray(b, GetWindowTextW(h, b, 512)); }
    static QString programOf(HWND h, DWORD *pid)
    {
        GetWindowThreadProcessId(h, pid);
        QString path;
        if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, *pid)) {
            wchar_t b[1024]; DWORD n = 1024;
            if (QueryFullProcessImageNameW(p, 0, b, &n)) path = QString::fromWCharArray(b, int(n));
            CloseHandle(p);
        }
        return path;
    }
    static bool elevated(DWORD pid)
    {
        const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!p) return true;
        HANDLE t = nullptr;
        const bool ok = OpenProcessToken(p, TOKEN_QUERY, &t);
        if (t) CloseHandle(t);
        CloseHandle(p);
        return !ok;
    }
    static bool cloaked(HWND h) { DWORD c = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &c, sizeof c); return c != 0; }
    static bool wanted(HWND h)
    {
        if (!IsWindowVisible(h) || GetAncestor(h, GA_ROOT) != h || cloaked(h)) return false;
        const LONG_PTR st = GetWindowLongPtrW(h, GWL_STYLE), ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        if ((st & WS_CHILD) || ((ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) && !(ex & WS_EX_APPWINDOW))) return false;
        if (st & WS_DISABLED && !GetWindow(h, GW_ENABLEDPOPUP)) return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId() || !GetWindowTextLengthW(h)) return false;
        static const QSet<QString> never = {"Progman", "WorkerW", "Shell_TrayWnd", "Shell_SecondaryTrayWnd", "Windows.UI.Core.CoreWindow", "XamlExplorerHostIslandWindow", "ForegroundStaging",
            "MultitaskingViewFrame", "TaskSwitcherWnd", "Shell_InputSwitchTopLevelWindow", "NotifyIconOverflowWindow", "TopLevelWindowForOverflowXamlIsland", "EdgeUiInputTopWndClass",
            "LockScreenControllerProxyWindow", "Shell_Dim", "tooltips_class32", "#32768", "SysShadow", "IME", "MSCTFIME UI", "AstralOverlay", "NativeHWNDHost", "DesktopWindowXamlSource"};
        const QString c = className(h);
        if (never.contains(c) || g_opt.ignore.contains(c.toLower())) return false;
        RECT r;
        return GetWindowRect(h, &r) && (IsIconic(h) || (r.right - r.left > 40 && r.bottom - r.top > 40));
    }
    // The names the Linux desktop's rules, icons and widgets know programs by.
    static QString aliasOf(const QString &exe, const QString &cls, const QString &title)
    {
        static const QHash<QString, QString> known = {
            {"windowsterminal", "kitty"}, {"wezterm-gui", "kitty"}, {"alacritty", "kitty"}, {"conhost", "kitty"}, {"openconsole", "kitty"}, {"explorer", "org.gnome.Nautilus"}, {"files", "org.gnome.Nautilus"}, {"astral", "org.gnome.Nautilus"}, {"brave", "brave-origin"},
            {"chrome", "google-chrome"}, {"msedge", "microsoft-edge"}, {"firefox", "firefox"}, {"zen", "zen"}, {"code", "code"}, {"cursor", "cursor"}, {"spotify", "spotify"},
            {"discord", "discord"}, {"vesktop", "vesktop"}, {"telegram", "org.telegram.desktop"}, {"obs64", "com.obsproject.Studio"}, {"vlc", "vlc"}, {"mpv", "mpv"}, {"steam", "steam"},
            {"steamwebhelper", "steam"}, {"notepad", "org.gnome.TextEditor"}, {"calculatorapp", "org.gnome.Calculator"}, {"systemsettings", "org.gnome.Settings"}, {"photos", "org.gnome.Loupe"}};
        const QString low = exe.toLower();
        if (cls == "ConsoleWindowClass" || cls == "CASCADIA_HOSTING_WINDOW_CLASS") return "kitty";
        if (low == "applicationframehost") return title.isEmpty() ? "app" : known.value(QString(title).toLower().remove(' '), QString(title).replace(' ', '-').toLower());
        return known.value(low, exe.isEmpty() ? cls : exe);
    }

    void consider(HWND h)
    {
        if (m_all.contains(h) || m_skipped.contains(h) || !wanted(h)) return;
        DWORD pid = 0;
        const QString path = programOf(h, &pid);
        if (elevated(pid) && !IsUserAnAdmin()) { m_skipped.insert(h); return; } // Windows won't let us touch it
        auto *m = new Managed;
        m->h = h;
        Win w;
        w.id = quintptr(h);
        w.exe = path.section('\\', -1).section('.', 0, -2);
        w.title = w.initialTitle = titleOf(h);
        const QString cls = className(h);
        w.cls = m->cls = aliasOf(w.exe, cls, w.title);
        w.pid = pid;
        const HANDLE before = GetPropW(h, PROP_STYLE); // hidden and back: we took its frame already
        m->stripped = before;
        if (GetPropW(h, PROP_GLASS)) { m->layeredByUs = true; m->alpha = -1; }
        const LONG_PTR st = before ? LONG_PTR(before) : GetWindowLongPtrW(h, GWL_STYLE), ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        w.resizable = st & WS_THICKFRAME;
        w.floating = !w.resizable || GetWindow(h, GW_OWNER) || cls == "#32770" || (ex & WS_EX_TOPMOST) || (ex & WS_EX_DLGMODALFRAME) || cls == "OperationStatusWindow" || w.exe.compare(u"astral-control", Qt::CaseInsensitive) == 0 || g_opt.floating.contains(w.exe.toLower());
        w.minimized = IsIconic(h);
        WINDOWPLACEMENT wp{};
        wp.length = sizeof wp;
        GetWindowPlacement(h, &wp);
        m->zoomed = IsZoomed(h) || (w.minimized && (wp.flags & WPF_RESTORETOMAXIMIZED));
        m->original = wp.rcNormalPosition;
        if (m->zoomed && !w.minimized) ShowWindowAsync(h, SW_SHOWNOACTIVATE);
        SetPropW(h, PROP_PARKED, HANDLE(1)); // so the guard can find it
        const BOOL yes = TRUE;
        DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &yes, sizeof yes);
        if (g_opt.regionCorners) {
            const DWM_WINDOW_CORNER_PREFERENCE square = DWMWCP_DONOTROUND;
            DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &square, sizeof square);
        }
        const COLORREF none = DWMWA_COLOR_NONE;
        DwmSetWindowAttribute(h, DWMWA_BORDER_COLOR, &none, sizeof none);
        if (!before && m_started && packaged(pid)) QTimer::singleShot(900, this, [this, h, exe = w.exe] { if (Managed *m = m_all.value(h)) { strip(m, exe); measure(m); } });
        else strip(m, w.exe);
        measure(m);
        RECT f;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &f, sizeof f))) w.floatRect = logical(QRect(f.left, f.top, f.right - f.left, f.bottom - f.top));
        if (w.floating && !w.resizable && !GetWindow(h, GW_OWNER)) // Hyprland opens these in the middle
            if (auto *s = screenAt(w.floatRect.center())) w.floatRect.moveCenter(QRectF(s->screen->geometry()).center());
        // A window that opened somewhere off the screens
        if (!screenAt(w.floatRect.center()) || w.floatRect.isEmpty() || !QRectF(screenAt(w.floatRect.center())->screen->geometry()).intersects(w.floatRect))
            w.floatRect = QRectF(200, 140, qMax(400.0, w.floatRect.width()), qMax(300.0, w.floatRect.height()));
        m_all.insert(h, m);
        { QMutexLocker l(&g_in.lock); g_in.windows.insert(quintptr(h)); }
        emit opened(w);
        if (GetForegroundWindow() == h) emit focused(quintptr(h));
    }
    static bool packaged(DWORD pid)
    {
        const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!p) return false;
        UINT32 n = 0;
        const LONG r = GetPackageFullName(p, &n, nullptr);
        CloseHandle(p);
        return r == ERROR_INSUFFICIENT_BUFFER;
    }
    // Windows' own title bar goes, a program's own stays.
    void strip(Managed *m, const QString &exe)
    {
        if (!g_opt.stripTitlebars || g_opt.keepTitlebar.contains(exe.toLower()) || IsIconic(m->h)) return;
        const LONG_PTR st = GetWindowLongPtrW(m->h, GWL_STYLE);
        if ((st & WS_CAPTION) != WS_CAPTION || !(st & WS_THICKFRAME)) return;
        RECT w, c;
        POINT top{0, 0};
        GetWindowRect(m->h, &w);
        GetClientRect(m->h, &c);
        ClientToScreen(m->h, &top);
        if (top.y - w.top < GetSystemMetrics(SM_CYCAPTION)) return;
        SetPropW(m->h, PROP_STYLE, HANDLE(st));
        SetWindowLongPtrW(m->h, GWL_STYLE, st & ~(WS_CAPTION | WS_THICKFRAME));
        SetWindowPos(m->h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
        m->stripped = true;
    }
    void setTitlebars(bool on) override
    {
        g_opt.stripTitlebars = !on;
        for (Managed *m : std::as_const(m_all)) {
            if (on && m->stripped) {
                if (const HANDLE s = GetPropW(m->h, PROP_STYLE)) SetWindowLongPtrW(m->h, GWL_STYLE, LONG_PTR(s));
                RemovePropW(m->h, PROP_STYLE);
                SetWindowPos(m->h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
                m->stripped = false;
            } else if (!on) {
                DWORD pid; strip(m, programOf(m->h, &pid).section('\\', -1).section('.', 0, -2));
            }
            measure(m);
        }
    }
    static void measure(Managed *m)
    {
        RECT w, f;
        if (IsIconic(m->h) || !GetWindowRect(m->h, &w) || FAILED(DwmGetWindowAttribute(m->h, DWMWA_EXTENDED_FRAME_BOUNDS, &f, sizeof f))) return;
        const RECT g{f.left - w.left, f.top - w.top, w.right - f.right, w.bottom - f.bottom};
        for (LONG v : {g.left, g.top, g.right, g.bottom}) if (v < 0 || v > 40) return; // mid-change
        m->margin = g;
    }
    void release(Managed *m, bool restore)
    {
        { QMutexLocker l(&g_in.lock); g_in.windows.remove(quintptr(m->h)); }
        if (m->ring) DestroyWindow(m->ring);
        if (restore && IsWindow(m->h)) {
            SetWindowRgn(m->h, nullptr, TRUE);
            if (m->layeredByUs) {
                RemovePropW(m->h, PROP_GLASS);
                SetLayeredWindowAttributes(m->h, 0, 255, LWA_ALPHA);
                SetWindowLongPtrW(m->h, GWL_EXSTYLE, GetWindowLongPtrW(m->h, GWL_EXSTYLE) & ~WS_EX_LAYERED);
            }
            const DWM_WINDOW_CORNER_PREFERENCE def = DWMWCP_DEFAULT;
            DwmSetWindowAttribute(m->h, DWMWA_WINDOW_CORNER_PREFERENCE, &def, sizeof def);
            const COLORREF color = DWMWA_COLOR_DEFAULT;
            DwmSetWindowAttribute(m->h, DWMWA_BORDER_COLOR, &color, sizeof color);
            const BOOL no = FALSE;
            DwmSetWindowAttribute(m->h, DWMWA_TRANSITIONS_FORCEDISABLED, &no, sizeof no);
            if (const HANDLE s = GetPropW(m->h, PROP_STYLE)) SetWindowLongPtrW(m->h, GWL_STYLE, (GetWindowLongPtrW(m->h, GWL_STYLE) & ~(WS_CAPTION | WS_THICKFRAME)) | (LONG_PTR(s) & (WS_CAPTION | WS_THICKFRAME)));
            RemovePropW(m->h, PROP_STYLE);
            RemovePropW(m->h, PROP_PARKED);
            const RECT &o = m->original;
            if (IsIconic(m->h)) {
                WINDOWPLACEMENT p{};
                p.length = sizeof p;
                GetWindowPlacement(m->h, &p);
                p.rcNormalPosition = o;
                p.showCmd = SW_SHOWMINNOACTIVE;
                p.flags = WPF_ASYNCWINDOWPLACEMENT | (m->zoomed ? WPF_RESTORETOMAXIMIZED : 0);
                SetWindowPlacement(m->h, &p);
            } else {
                SetWindowPos(m->h, nullptr, o.left, o.top, o.right - o.left, o.bottom - o.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
                if (m->zoomed) ShowWindowAsync(m->h, SW_SHOWMAXIMIZED);
            }
        }
        delete m;
    }
    void lost(HWND h)
    {
        m_skipped.remove(h);
        if (Managed *m = m_all.take(h)) {
            release(m, false);
            emit gone(quintptr(h));
        }
    }

    // ── Events ──────────────────────────────────────────────────────────────
    static void CALLBACK event(HWINEVENTHOOK, DWORD e, HWND h, LONG object, LONG child, DWORD, DWORD)
    {
        if (g_wm && ((object == OBJID_WINDOW && child == CHILDID_SELF && h) || e == EVENT_SYSTEM_DESKTOPSWITCH)) g_wm->happened(e, h);
    }
    void happened(DWORD e, HWND h)
    {
        switch (e) {
        case EVENT_SYSTEM_DESKTOPSWITCH: g_in.super = false; break; // a UAC prompt ate the release
        case EVENT_SYSTEM_FOREGROUND: {
            const HWND root = GetAncestor(h, GA_ROOT);
            consider(root);
            emit focused(m_all.contains(root) ? quintptr(root) : 0);
            m_raise = true;
            QTimer::singleShot(0, this, [this] { orderRings(); });
            break;
        }
        case EVENT_OBJECT_SHOW: case EVENT_OBJECT_UNCLOAKED: consider(h); break;
        case EVENT_OBJECT_CREATE: break;
        case EVENT_OBJECT_DESTROY: lost(h); break;
        case EVENT_OBJECT_HIDE: case EVENT_OBJECT_CLOAKED: if (m_all.contains(h) && (!IsWindowVisible(h) || cloaked(h))) lost(h); break;
        case EVENT_OBJECT_NAMECHANGE:
            if (m_all.contains(h)) emit renamed(quintptr(h), titleOf(h));
            else consider(h); // some get their title only after they appear
            break;
        case EVENT_SYSTEM_MINIMIZESTART: if (m_all.contains(h)) emit minimizeChanged(quintptr(h), true); break;
        case EVENT_SYSTEM_MINIMIZEEND:
            if (Managed *m = m_all.value(h)) { m->placed = false; measure(m); emit minimizeChanged(quintptr(h), false); }
            break;
        case EVENT_SYSTEM_MOVESIZESTART: m_moving = h; break;
        case EVENT_SYSTEM_MOVESIZEEND:
            m_moving = nullptr;
            if (Managed *m = m_all.value(h)) emit userMoved(quintptr(h), seen(m), true);
            break;
        case EVENT_OBJECT_LOCATIONCHANGE: if (Managed *m = m_all.value(h)) moved(m); break;
        }
    }
    QRect seenNative(Managed *m) const
    {
        RECT w;
        GetWindowRect(m->h, &w);
        return {QPoint(w.left + m->margin.left, w.top + m->margin.top), QPoint(w.right - m->margin.right - 1, w.bottom - m->margin.bottom - 1)};
    }
    QRectF seen(Managed *m) const { return logical(seenNative(m)); }
    void moved(Managed *m)
    {
        if (IsIconic(m->h) || !m->placed || g_in.dragging) return;
        if (m_moving == m->h) { emit userMoved(quintptr(m->h), seen(m), false); return; }
        const QRect now = seenNative(m);
        if (!m->visible || now == m->wanted) return;
        // Did it go fullscreen by itself (F11, a video)?
        bool full = false;
        for (ShellScreen *s : ShellScreen::all()) full |= now == s->nativeGeometry() || QRect(now).adjusted(-9, -9, 9, 9).contains(s->nativeGeometry());
        if (full && !m->appFull && !IsZoomed(m->h)) { m->appFull = true; emit fullscreenAsked(quintptr(m->h), true); return; }
        if (!full && m->appFull) { m->appFull = false; m->fights = 0; emit fullscreenAsked(quintptr(m->h), false); return; }
        // Anything else: a program with ideas of its own. Put it back, but
        // don't quarrel for ever.
        if (!m_fix.isActive()) { m_fix.setSingleShot(true); connect(&m_fix, &QTimer::timeout, this, &WinWm::putBack, Qt::UniqueConnection); m_fix.start(60); }
        m_fixing.insert(m->h);
    }
    void putBack()
    {
        for (HWND h : std::as_const(m_fixing)) {
            Managed *m = m_all.value(h);
            if (!m || !m->visible || !m->placed || m_moving == h || IsIconic(h)) continue;
            if (IsZoomed(h)) { ShowWindowAsync(h, SW_SHOWNOACTIVATE); }
            if (seenNative(m) == m->wanted || ++m->fights > 25) continue;
            put(m, m->wanted, true);
        }
        m_fixing.clear();
    }
    void poll()
    {
        const QList<HWND> all = m_all.keys();
        for (HWND h : all) {
            if (!IsWindow(h)) { lost(h); continue; }
            Managed *m = m_all.value(h);
            m->fights = 0;
            // Fully opaque for a while: no need to stay layered (games and
            // video are faster without).
            if (m->layeredByUs && m->alpha >= 0.999 && nowMs() - m->opaqueSince > 1500) {
                SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~WS_EX_LAYERED);
                RemovePropW(h, PROP_GLASS);
                m->layeredByUs = false;
            }
        }
        const HKL kl = GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
        if (kl && kl != m_layout) { const bool first = !m_layout; m_layout = kl; if (!first) emit layoutChanged(); }
        orderRings();
        for (HWND v : std::as_const(m_vignettes)) SetWindowPos(v, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    // ── Moving things ───────────────────────────────────────────────────────
    void put(Managed *m, const QRect &r, bool show)
    {
        QRect o(r.x() - m->margin.left, r.y() - m->margin.top, r.width() + m->margin.left + m->margin.right, r.height() + m->margin.top + m->margin.bottom);
        if (!show) o.moveTop(GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) + 2000);
        // The next frame overtakes a slow program instead of waiting for it.
        SetWindowPos(m->h, nullptr, o.x(), o.y(), o.width(), o.height(), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS | SWP_NOSENDCHANGING);
    }
    void place(const QList<Frame> &frames) override
    {
        bool full = false;
        for (const Frame &f : frames) {
            Managed *m = m_all.value(HWND(f.id));
            if (!m || IsIconic(m->h)) continue;
            if (!m->placed) { if (IsZoomed(m->h)) ShowWindowAsync(m->h, SW_SHOWNOACTIVATE); measure(m); }
            const QRect r = native(f.rect);
            if (!m->placed || r != m->wanted || f.visible != m->visible) put(m, r, f.visible);
            m->wanted = r;
            m->visible = f.visible;
            m->placed = true;
            fade(m, f.alpha);
        }
        for (Managed *m : std::as_const(m_all))
            if (m->visible && m->placed && !IsIconic(m->h))
                for (ShellScreen *s : ShellScreen::all()) full |= m->wanted == s->nativeGeometry();
        platform::yieldTop(full);
    }
    void fade(Managed *m, double alpha)
    {
        if (!g_opt.opacity) alpha = alpha > 0.5 ? 1 : alpha;
        if (qAbs(alpha - m->alpha) < 0.002) return;
        const LONG_PTR ex = GetWindowLongPtrW(m->h, GWL_EXSTYLE);
        if (!m->layeredByUs) {
            if (ex & WS_EX_LAYERED) return; // it draws its own transparency
            SetWindowLongPtrW(m->h, GWL_EXSTYLE, ex | WS_EX_LAYERED);
            SetPropW(m->h, PROP_GLASS, HANDLE(1));
            m->layeredByUs = true;
        }
        SetLayeredWindowAttributes(m->h, 0, BYTE(qRound(qBound(0.0, alpha, 1.0) * 255)), LWA_ALPHA);
        m->alpha = alpha;
        if (alpha >= 0.999) m->opaqueSince = nowMs();
    }
    void decorate(quintptr id, const QRectF &rect, const Decoration &d) override
    {
        Managed *m = m_all.value(HWND(id));
        if (!m) return;
        if (!d.visible || IsIconic(m->h)) {
            if (m->ring) { DestroyWindow(m->ring); m->ring = nullptr; m->ringSize = {}; }
            return;
        }
        const ShellScreen *s = screenAt(rect.center());
        const double k = s ? s->dpr() : 1;
        const QRect r = native(rect);
        shape(m, r.size(), d.rounding * k);
        const int border = qRound(d.border * k), edge = border + (d.shadow ? qRound(d.range * k) : 0);
        if (edge <= 0) return;
        const QPoint at = r.topLeft() - QPoint(edge, edge);
        if (!m->ring) { m->ring = overlayWindow(L"border"); m->ringSize = {}; }
        if (m->ringSize != r.size() || !(m->look == d)) {
            Canvas c(r.width() + 2 * edge, r.height() + 2 * edge);
            if (c.img.isNull()) return;
            paintRing(c.img, r.size(), edge, border, d, k);
            c.show(m->ring, at);
            m->ringSize = r.size();
            m->look = d;
            if (!IsWindowVisible(m->ring)) { ShowWindow(m->ring, SW_SHOWNA); m_raise = true; }
        } else {
            SetWindowPos(m->ring, nullptr, at.x(), at.y(), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
        }
        if (m_raise) QTimer::singleShot(0, this, [this] { orderRings(); });
        m_raise = false;
    }
    // The corners: cut out of the window itself, under the border's inner edge.
    void shape(Managed *m, const QSize &size, double radius)
    {
        if (!g_opt.regionCorners || (m->shaped == size && m->shapedRadius == radius)) return;
        m->shaped = size;
        m->shapedRadius = radius;
        if (radius < 1) { SetWindowRgn(m->h, nullptr, TRUE); return; }
        const int x = m->margin.left, y = m->margin.top, dia = qRound(radius * 2);
        SetWindowRgn(m->h, CreateRoundRectRgn(x, y, x + size.width() + 1, y + size.height() + 1, dia, dia), TRUE);
    }
    // Each ring sits right above its own window.
    void orderRings()
    {
        for (Managed *m : std::as_const(m_all)) {
            if (!m->ring) continue;
            const HWND above = GetWindow(m->h, GW_HWNDPREV);
            if (above == m->ring) continue;
            const bool top = GetWindowLongPtrW(m->h, GWL_EXSTYLE) & WS_EX_TOPMOST, ringTop = GetWindowLongPtrW(m->ring, GWL_EXSTYLE) & WS_EX_TOPMOST;
            if (top != ringTop) SetWindowPos(m->ring, top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
            // (the lowest topmost window can't be followed by a normal one)
            const bool aboveTop = above && (GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST);
            SetWindowPos(m->ring, !above || (aboveTop && !top) ? HWND_TOP : above, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
        }
    }
    static void paintRing(QImage &img, const QSize &content, int edge, int border, const Decoration &d, double k)
    {
        const double R = d.rounding * k, hw = content.width() / 2.0, hh = content.height() / 2.0, cx = edge + hw, cy = edge + hh;
        const double range = qMax(1.0, d.range * k);
        const QColor sc = d.shadowColor;
        QList<Lab> stops;
        for (const QColor &c : d.colors) stops << toLab(c);
        // Hyprland's gradient (border.frag): the angle picks a corner, the
        // colour runs from there.
        double ang = std::fmod(d.angle, 360) * M_PI / 180;
        if (ang < 0) ang += 2 * M_PI;
        bool fx = false, fy = false;
        if (ang > 4.71) { fy = true; ang = 6.28 - ang; }
        else if (ang > 3.14) { fx = fy = true; ang -= 3.14; }
        else if (ang > 1.57) { fx = true; ang = 3.14 - ang; }
        const double sine = std::sin(ang), W = content.width() + 2 * border, H = content.height() + 2 * border;
        const auto ringColor = [&](int x, int y) -> QRgb {
            if (stops.size() == 1) return d.colors[0].rgba();
            double u = (x - edge + border + 0.5) / W, v = (y - edge + border + 0.5) / H;
            if (fx) u = 1 - u;
            if (fy) v = 1 - v;
            const double p = qBound(0.0, v * sine + u * (1 - sine), 1.0) * (stops.size() - 1);
            const int i = qMin(int(p), int(stops.size()) - 2);
            const double t = p - i;
            const Lab &a = stops[i], &b = stops[i + 1];
            return fromLab({a.l + (b.l - a.l) * t, a.a + (b.a - a.a) * t, a.b + (b.b - a.b) * t, a.alpha + (b.alpha - a.alpha) * t});
        };
        const int skip = int(std::ceil(R)) + 1; // rows and columns with nothing but the inside
        for (int y = 0; y < img.height(); ++y) {
            auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
            const bool middle = y > edge + skip && y < edge + content.height() - skip;
            const bool band = y >= edge + skip * 0 && y < edge + content.height();
            for (int x = 0; x < img.width(); ++x) {
                if (middle && x == edge + 1) x = edge + content.width() - 1;
                else if (band && !middle && x == edge + skip + 1 && y > edge && y < edge + content.height() - 1) x = edge + content.width() - skip - 1;
                // Distance to the rounded content box; inside is negative.
                const double qx = std::abs(x + 0.5 - cx) - hw + R, qy = std::abs(y + 0.5 - cy) - hh + R;
                const double dist = std::hypot(qMax(qx, 0.0), qMax(qy, 0.0)) + qMin(qMax(qx, qy), 0.0) - R;
                if (dist <= -0.5) continue;
                double ring = qBound(0.0, dist + 0.5, 1.0) * qBound(0.0, border - dist + 0.5, 1.0);
                double r = 0, g = 0, b = 0, a = 0;
                if (d.shadow && dist > border - 0.5) {
                    const double t = qBound(0.0, (dist - border) / range, 1.0);
                    a = sc.alphaF() * std::pow(1 - t, d.power) * qBound(0.0, dist - border + 0.5, 1.0);
                    r = sc.redF() * a; g = sc.greenF() * a; b = sc.blueF() * a;
                }
                if (ring > 0) {
                    const QRgb c = ringColor(x, y);
                    ring *= qAlpha(c) / 255.0;
                    r = r * (1 - ring) + qRed(c) / 255.0 * ring; g = g * (1 - ring) + qGreen(c) / 255.0 * ring; b = b * (1 - ring) + qBlue(c) / 255.0 * ring; a = a * (1 - ring) + ring;
                }
                line[x] = qRgba(qRound(r * 255), qRound(g * 255), qRound(b * 255), qRound(a * 255));
            }
        }
    }

    // ── Focus ───────────────────────────────────────────────────────────────
    void focus(quintptr id) override
    {
        if (id) { forceForeground(HWND(id)); return; }
        if (const HWND desk = GetShellWindow()) forceForeground(desk);
    }
    void close(quintptr id) override { PostMessageW(HWND(id), WM_CLOSE, 0, 0); }
    void minimize(quintptr id, bool on) override { ShowWindowAsync(HWND(id), on ? SW_MINIMIZE : SW_RESTORE); }
    void setHotKeys(const QList<HotKey> &k) override { QMutexLocker l(&g_in.lock); g_in.keys = k; }
    void moveCursor(const QPointF &p) override { const QPoint n = native(p); SetCursorPos(n.x(), n.y()); }
    QPointF cursor() const override { POINT p{}; GetCursorPos(&p); return logical(QPoint(p.x, p.y)); }
    bool capsLock() const override { return GetKeyState(VK_CAPITAL) & 1; }
    QString keymap() const override { return readable(m_layout ? m_layout : GetKeyboardLayout(0)); }

    // ── The pointer ─────────────────────────────────────────────────────────
    void pointer(POINT p)
    {
        g_in.moveQueued = false;
        GetCursorPos(&p);
        if (g_in.dragging) { drag(p); return; }
        if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) return;
        const HWND h = rootAt(p);
        if (h == m_hover) return;
        m_hover = h;
        if (!m_all.contains(h)) return;
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid == GetCurrentProcessId()) return; // a panel has the keyboard
        // An open menu or dialog of the focused program keeps the focus.
        GUITHREADINFO gi{};
        gi.cbSize = sizeof gi;
        if (GetGUIThreadInfo(GetWindowThreadProcessId(GetForegroundWindow(), nullptr), &gi) && (gi.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_INMOVESIZE))) return;
        emit hovered(quintptr(h));
    }
    void beginDrag(quintptr id, bool resize, POINT p)
    {
        Managed *m = m_all.value(HWND(id));
        if (!m) { g_in.dragging = false; return; }
        m_drag = {HWND(id), resize, QPoint(p.x, p.y), m->wanted, false};
        const Win *w = Wm::get()->win(id);
        m_drag.floating = w && w->floating;
        const QRect r = m->wanted;
        m_drag.left = p.x < r.center().x();
        m_drag.top = p.y < r.center().y();
        focus(id);
        SetWindowPos(m->h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
    void drag(POINT p)
    {
        Managed *m = m_all.value(m_drag.h);
        if (!m) return;
        const QPoint d = QPoint(p.x, p.y) - m_drag.from;
        if (m_drag.resize && !m_drag.floating) {
            const QPointF step = QPointF(QPoint(p.x, p.y) - m_drag.last) / qMax(1.0, ShellScreen::all().value(0) ? ShellScreen::all().value(0)->dpr() : 1);
            if (std::abs(step.x()) + std::abs(step.y()) < 4) return;
            m_drag.last = QPoint(p.x, p.y);
            emit tileResized(quintptr(m->h), step.x(), step.y());
            return;
        }
        QRect r = m_drag.rect;
        if (!m_drag.resize) r.translate(d);
        else {
            if (m_drag.left) r.setLeft(qMin(r.left() + d.x(), r.right() - 120)); else r.setRight(qMax(r.right() + d.x(), r.left() + 120));
            if (m_drag.top) r.setTop(qMin(r.top() + d.y(), r.bottom() - 80)); else r.setBottom(qMax(r.bottom() + d.y(), r.top() + 80));
        }
        put(m, r, true);
        m->wanted = r;
        emit userMoved(quintptr(m->h), logical(r), false);
    }
    void endDrag()
    {
        Managed *m = m_all.value(m_drag.h);
        const bool tile = m_drag.resize && !m_drag.floating;
        m_drag.h = nullptr;
        if (m && !tile) emit userMoved(quintptr(m->h), logical(m->wanted), true);
    }

    // ── Three fingers on the touchpad ───────────────────────────────────────
    void touchpad()
    {
        WNDCLASSW c{};
        c.lpfnWndProc = [](HWND h, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
            if (msg == WM_INPUT && g_wm) g_wm->contact(HRAWINPUT(l));
            return DefWindowProcW(h, msg, w, l);
        };
        c.hInstance = GetModuleHandleW(nullptr);
        c.lpszClassName = L"AstralTouch";
        RegisterClassW(&c);
        const HWND h = CreateWindowExW(0, c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, c.hInstance, nullptr);
        RAWINPUTDEVICE d{0x0D, 0x05, RIDEV_INPUTSINK, h};
        RegisterRawInputDevices(&d, 1, sizeof d);
    }
    struct Pad { std::vector<BYTE> parsed; std::vector<USHORT> fingers; LONG min = 0, max = 1; double mm = 110; USHORT root = 0; };
    void contact(HRAWINPUT in)
    {
        UINT size = 0;
        GetRawInputData(in, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
        std::vector<BYTE> buf(size);
        if (GetRawInputData(in, RID_INPUT, buf.data(), &size, sizeof(RAWINPUTHEADER)) != size || !size) return;
        auto *raw = reinterpret_cast<RAWINPUT *>(buf.data());
        if (raw->header.dwType != RIM_TYPEHID) return;
        Pad &pad = m_pads[raw->header.hDevice];
        if (pad.parsed.empty()) {
            UINT n = 0;
            GetRawInputDeviceInfoW(raw->header.hDevice, RIDI_PREPARSEDDATA, nullptr, &n);
            if (!n) return;
            pad.parsed.resize(n);
            GetRawInputDeviceInfoW(raw->header.hDevice, RIDI_PREPARSEDDATA, pad.parsed.data(), &n);
            HIDP_CAPS caps;
            const auto pd = reinterpret_cast<PHIDP_PREPARSED_DATA>(pad.parsed.data());
            if (HidP_GetCaps(pd, &caps) != HIDP_STATUS_SUCCESS) return;
            std::vector<HIDP_VALUE_CAPS> vals(caps.NumberInputValueCaps);
            USHORT count = caps.NumberInputValueCaps;
            HidP_GetValueCaps(HidP_Input, vals.data(), &count, pd);
            for (USHORT i = 0; i < count; ++i) {
                const auto &v = vals[i];
                const USAGE u = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
                if (v.UsagePage == 0x01 && u == 0x30 && v.LinkCollection) {
                    pad.fingers.push_back(v.LinkCollection);
                    pad.min = v.LogicalMin;
                    pad.max = qMax(v.LogicalMin + 1, v.LogicalMax);
                    int e = v.UnitsExp > 7 ? int(v.UnitsExp) - 16 : int(v.UnitsExp);
                    double cm = v.PhysicalMax * std::pow(10, e) * (v.Units == 0x13 ? 2.54 : 1);
                    if (cm > 4 && cm < 30) pad.mm = cm * 10;
                }
            }
        }
        const auto pd = reinterpret_cast<PHIDP_PREPARSED_DATA>(pad.parsed.data());
        for (DWORD r = 0; r < raw->data.hid.dwCount; ++r) {
            auto *rep = reinterpret_cast<PCHAR>(raw->data.hid.bRawData + r * raw->data.hid.dwSizeHid);
            const ULONG len = raw->data.hid.dwSizeHid;
            ULONG n = 0;
            if (HidP_GetUsageValue(HidP_Input, 0x0D, 0, 0x54, &n, pd, rep, len) != HIDP_STATUS_SUCCESS) continue; // contact count
            QHash<ULONG, double> now;
            for (USHORT link : pad.fingers) {
                USAGE pressed[8]; ULONG many = 8;
                if (HidP_GetUsages(HidP_Input, 0x0D, link, pressed, &many, pd, rep, len) != HIDP_STATUS_SUCCESS) continue;
                if (std::find(pressed, pressed + many, 0x42) == pressed + many) continue; // tip switch
                ULONG id = 0, x = 0;
                HidP_GetUsageValue(HidP_Input, 0x0D, link, 0x51, &id, pd, rep, len);
                if (HidP_GetUsageValue(HidP_Input, 0x01, link, 0x30, &x, pd, rep, len) == HIDP_STATUS_SUCCESS) now[id] = double(LONG(x) - pad.min) / (pad.max - pad.min) * pad.mm;
            }
            if (n == 0) continue; // (the rest of a report that came in parts)
            if (now.size() == 3) {
                if (!m_swiping) { m_swiping = true; m_touch = now; emit swipe(0, 0); continue; }
                double sum = 0; int same = 0;
                for (auto it = now.begin(); it != now.end(); ++it)
                    if (m_touch.contains(it.key())) { sum += it.value() - m_touch[it.key()]; ++same; }
                if (same) emit swipe(1, sum / same * 39.37); // libinput's unit: 1000 per inch
                m_touch = now;
            } else if (m_swiping) {
                m_swiping = false;
                emit swipe(2, 0);
            }
        }
    }

    // ── The whole screen's look ─────────────────────────────────────────────
    void screenEffect(double strength, const QColor &a, const QColor &b) override
    {
        m_strength = g_opt.screenEffect ? strength : 0;
        m_accent = a.isValid() && b.isValid() ? QColor::fromRgbF((a.redF() + b.redF()) / 2, (a.greenF() + b.greenF()) / 2, (a.blueF() + b.blueF()) / 2) : a;
        for (HWND h : std::as_const(m_vignettes)) DestroyWindow(h);
        m_vignettes.clear();
        if (m_strength > 0)
            for (ShellScreen *s : ShellScreen::all()) {
                const QRect g = s->nativeGeometry();
                Canvas c(g.width(), g.height());
                if (c.img.isNull()) continue;
                for (int y = 0; y < g.height(); ++y) {
                    auto *line = reinterpret_cast<QRgb *>(c.img.scanLine(y));
                    const double v = ((y + 0.5) / g.height() - 0.5) * 1.1;
                    for (int x = 0; x < g.width(); ++x) {
                        const double u = (x + 0.5) / g.width() - 0.5, r = std::sqrt(u * u + v * v), t = qBound(0.0, (r - 0.45) / 0.5, 1.0);
                        // A little noise, or the slow slope shows as rings.
                        const double alpha = t * t * (3 - 2 * t) * 0.2 * m_strength * 255 + (((x * 7 + y * 13) & 15) / 16.0 - 0.5);
                        line[x] = t > 0 ? qRgba(0, 0, 0, qBound(0, qRound(alpha), 255)) : 0;
                    }
                }
                const HWND h = overlayWindow(L"vignette");
                c.show(h, g.topLeft());
                SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                m_vignettes << h;
            }
        tint();
    }
    void colorTemperature(int k) override { m_kelvin = k; tint(); }
    // Saturation, the accent's glow in the shadows, and the night light, as
    // one colour matrix over the finished picture.
    void tint()
    {
        double wr = 1, wg = 1, wb = 1;
        if (m_kelvin > 0) { // Tanner Helland's fit of a black body
            const double t = m_kelvin / 100.0;
            wr = t <= 66 ? 1 : qBound(0.0, 329.698727446 * std::pow(t - 60, -0.1332047592) / 255, 1.0);
            wg = qBound(0.0, (t <= 66 ? 99.4708025861 * std::log(t) - 161.1195681661 : 288.1221695283 * std::pow(t - 60, -0.0755148492)) / 255, 1.0);
            wb = t >= 66 ? 1 : t <= 19 ? 0 : qBound(0.0, (138.5177312231 * std::log(t - 10) - 305.0447927307) / 255, 1.0);
        }
        if (m_strength <= 0 && m_kelvin <= 0 && !m_magnifier) return;
        if (!m_magnifier) { if (!MagInitialize()) return; m_magnifier = true; }
        const double s = 1 + 0.08 * m_strength, lr = 0.299, lg = 0.587, lb = 0.114, w[3] = {wr, wg, wb};
        const double lift[3] = {0.035 * m_strength * m_accent.redF(), 0.035 * m_strength * m_accent.greenF(), 0.035 * m_strength * m_accent.blueF()};
        MAGCOLOREFFECT e{};
        const double lum[3] = {lr, lg, lb};
        for (int in = 0; in < 3; ++in)
            for (int out = 0; out < 3; ++out)
                e.transform[in][out] = float(((1 - s) * lum[in] + (in == out ? s : 0) - lift[out] * lum[in]) * w[out]);
        e.transform[3][3] = 1;
        for (int out = 0; out < 3; ++out) e.transform[4][out] = float(lift[out] * w[out]);
        e.transform[4][4] = 1;
        MagSetFullscreenColorEffect(&e);
    }

    void readOptions()
    {
        QFile f(paths::home() + "/.config/astral/astral.json");
        if (!f.open(QIODevice::ReadOnly)) return;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        g_opt.regionCorners = o["corners"].toString("exact") != "windows";
        g_opt.stripTitlebars = o["hideTitlebars"].toBool(true);
        g_opt.screenEffect = o["screenEffect"].toBool(true);
        g_opt.opacity = o["windowOpacity"].toBool(true);
        const auto set = [&](const char *k) { QSet<QString> s; for (const auto &v : o[QLatin1String(k)].toArray()) s << v.toString().toLower(); return s; };
        g_opt.keepTitlebar = set("keepTitlebar"); g_opt.ignore = set("ignoreWindows"); g_opt.floating = set("floatPrograms");
    }

private:
    QHash<HWND, Managed *> m_all;
    QSet<HWND> m_skipped, m_fixing;
    QList<HWINEVENTHOOK> m_hooks;
    QTimer m_poll, m_fix;
    HWND m_moving = nullptr, m_hover = nullptr;
    HKL m_layout = nullptr;
    bool m_started = false, m_raise = false, m_magnifier = false, m_swiping = false;
    struct { HWND h = nullptr; bool resize = false; QPoint from; QRect rect; bool floating = false, left = false, top = false; QPoint last; } m_drag;
    QHash<HANDLE, Pad> m_pads;
    QHash<ULONG, double> m_touch;
    double m_strength = 0; int m_kelvin = 0; QColor m_accent;
    QList<HWND> m_vignettes;
};

void fire(int id) { if (g_wm) QMetaObject::invokeMethod(g_wm, [id] { if (g_wm) emit g_wm->hotKey(id); }, Qt::QueuedConnection); }
void queueMove(POINT p) { if (g_wm) QMetaObject::invokeMethod(g_wm, [p] { if (g_wm) g_wm->pointer(p); }, Qt::QueuedConnection); }
void dragStart(quintptr h, bool resize, POINT p) { if (g_wm) QMetaObject::invokeMethod(g_wm, [=] { if (g_wm) g_wm->beginDrag(h, resize, p); }, Qt::QueuedConnection); }
void dragEnd() { if (g_wm) QMetaObject::invokeMethod(g_wm, [] { if (g_wm) g_wm->endDrag(); }, Qt::QueuedConnection); }
}

NativeWm *NativeWm::create(QObject *parent) { return new WinWm(parent); }
