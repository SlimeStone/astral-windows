// The notification area. Programs hand their icons to whatever window is
// called Shell_TrayWnd; ours stands in front of Explorer's, keeps a copy, and
// passes everything on so Explorer still works too.
#include "win.h"
#include "platform.h"
#include <shellapi.h>
#include <QMutex>
#include <atomic>
#include <thread>

namespace platform {
namespace {
#pragma pack(push, 4)
struct Data32 { // NOTIFYICONDATAW as it travels: handles are 32 bits wide
    DWORD cbSize; DWORD hWnd; UINT uID; UINT uFlags; UINT uCallbackMessage; DWORD hIcon; WCHAR szTip[128];
    DWORD dwState, dwStateMask; WCHAR szInfo[256]; UINT uVersion; WCHAR szInfoTitle[64]; DWORD dwInfoFlags; GUID guidItem; DWORD hBalloonIcon;
};
struct TrayPacket { DWORD magic; DWORD message; Data32 data; };
struct RectPacket { DWORD magic; DWORD message; DWORD cb; DWORD hWnd; UINT uID; GUID guid; };
#pragma pack(pop)

struct Icon { HWND hwnd; UINT id, callback = 0, version = 0; GUID guid{}; bool hidden = false; TrayIcon shown; };
QList<Icon> s_icons;
QMutex s_lock;
quint64 s_next = 1;
HWND s_window = nullptr;
std::atomic<DWORD> s_thread{0};
std::thread s_worker;

void changed() { QMetaObject::invokeMethod(Bus::get(), &Bus::trayChanged, Qt::QueuedConnection); }

HWND explorers()
{
    for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_TrayWnd", nullptr));) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid != GetCurrentProcessId()) return h;
    }
    return nullptr;
}
QString programOf(HWND h, DWORD *pidOut = nullptr)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pidOut) *pidOut = pid;
    QString name;
    if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH * 2]; DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(p, 0, path, &n)) name = QString::fromWCharArray(path).section('\\', -1).section('.', 0, -2);
        CloseHandle(p);
    }
    return name;
}
void handle(const TrayPacket &p, size_t size)
{
    const Data32 &d = p.data;
    const HWND h = HWND(LONG_PTR(LONG(d.hWnd)));
    const auto has = [&](size_t end) { return size >= offsetof(TrayPacket, data) + end; };
    const bool byGuid = (d.uFlags & NIF_GUID) && has(offsetof(Data32, guidItem) + sizeof(GUID));
    QMutexLocker l(&s_lock);
    int at = -1;
    for (int i = 0; i < s_icons.size(); ++i)
        if (byGuid ? IsEqualGUID(s_icons[i].guid, d.guidItem) : s_icons[i].hwnd == h && s_icons[i].id == d.uID) { at = i; break; }
    if (p.message == NIM_DELETE) {
        if (at >= 0) { s_icons.removeAt(at); changed(); }
        return;
    }
    if (p.message == NIM_SETVERSION) {
        if (at >= 0) s_icons[at].version = d.uVersion;
        return;
    }
    if (p.message != NIM_ADD && p.message != NIM_MODIFY) return;
    if (at < 0) {
        const QString exe = programOf(h);
        if (!exe.compare("explorer", Qt::CaseInsensitive) || !IsWindow(h)) return; // its volume, network and battery: the bar has those
        Icon i;
        i.hwnd = h; i.id = d.uID;
        if (byGuid) i.guid = d.guidItem;
        i.shown.key = s_next++;
        i.shown.id = i.shown.title = exe;
        s_icons << i;
        at = s_icons.size() - 1;
    }
    Icon &i = s_icons[at];
    i.hwnd = h; i.id = d.uID;
    if (d.uFlags & NIF_MESSAGE) i.callback = d.uCallbackMessage;
    if (d.uFlags & NIF_TIP) i.shown.tip = QString::fromWCharArray(d.szTip, int(wcsnlen(d.szTip, 128)));
    if ((d.uFlags & NIF_STATE) && (d.dwStateMask & NIS_HIDDEN)) i.hidden = d.dwState & NIS_HIDDEN;
    if ((d.uFlags & NIF_ICON) && d.hIcon) i.shown.icon = QImage::fromHICON(HICON(LONG_PTR(LONG(d.hIcon))));
    changed();
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COPYDATA) {
        const auto *c = reinterpret_cast<const COPYDATASTRUCT *>(l);
        LRESULT r = TRUE;
        DWORD_PTR out = 0;
        if (const HWND real = explorers())
            if (SendMessageTimeoutW(real, m, w, l, SMTO_ABORTIFHUNG, 1500, &out)) r = LRESULT(out);
        if (c->dwData == 1 && c->lpData && c->cbData >= offsetof(TrayPacket, data) + offsetof(Data32, szTip)) {
            TrayPacket p{};
            memcpy(&p, c->lpData, qMin<size_t>(c->cbData, sizeof p));
            handle(p, c->cbData);
            r = TRUE;
        }
        return r;
    }
    if (m == WM_TIMER) {
        if (GetTopWindow(nullptr) != h) SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        QMutexLocker lock(&s_lock);
        const auto n = s_icons.size();
        s_icons.removeIf([](const Icon &i) { return !IsWindow(i.hwnd); });
        if (n != s_icons.size()) changed();
        return 0;
    }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    // Anything else a program sends to "the taskbar" is Explorer's to answer.
    if (m >= WM_USER) if (const HWND real = explorers()) { DWORD_PTR out = 0; SendMessageTimeoutW(real, m, w, l, SMTO_ABORTIFHUNG, 500, &out); return LRESULT(out); }
    return DefWindowProcW(h, m, w, l);
}
void broadcast() { SendNotifyMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0); }
void run()
{
    s_thread = GetCurrentThreadId();
    WNDCLASSW c{};
    c.lpfnWndProc = proc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"Shell_TrayWnd";
    RegisterClassW(&c);
    WNDCLASSW n{};
    n.lpfnWndProc = DefWindowProcW;
    n.hInstance = c.hInstance;
    n.lpszClassName = L"TrayNotifyWnd";
    RegisterClassW(&n);
    RECT r{0, 0, GetSystemMetrics(SM_CXSCREEN), 48};
    if (const HWND real = explorers()) GetWindowRect(real, &r);
    s_window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, c.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, c.hInstance, nullptr);
    CreateWindowExW(0, n.lpszClassName, L"", WS_CHILD, 0, 0, 0, 0, s_window, nullptr, c.hInstance, nullptr);
    ChangeWindowMessageFilterEx(s_window, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    SetWindowPos(s_window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(s_window, 1, 1000, nullptr);
    broadcast();
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
}
}

void startTray()
{
    if (qEnvironmentVariableIsSet("ASTRAL_NO_TRAY")) return;
    s_worker = std::thread(run);
}
void stopTray()
{
    if (!s_worker.joinable()) return;
    SetTimer(s_window, 2, 0, [](HWND h, UINT, UINT_PTR, DWORD) { DestroyWindow(h); }); // on its own thread
    PostMessageW(s_window, WM_NULL, 0, 0);
    PostThreadMessageW(s_thread, WM_QUIT, 0, 0);
    s_worker.join();
    broadcast(); // back to Explorer's
}
QList<TrayIcon> trayIcons()
{
    QMutexLocker l(&s_lock);
    QList<TrayIcon> out;
    for (const Icon &i : std::as_const(s_icons))
        if (!i.hidden && !i.shown.icon.isNull()) out << i.shown;
    return out;
}
void trayClick(quint64 key, Qt::MouseButton b)
{
    Icon i{};
    {
        QMutexLocker l(&s_lock);
        for (const Icon &x : std::as_const(s_icons)) if (x.shown.key == key) i = x;
    }
    if (!i.hwnd || !i.callback) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(i.hwnd, &pid);
    AllowSetForegroundWindow(pid);
    POINT p;
    GetCursorPos(&p);
    const auto send = [&](UINT msg) {
        if (i.version >= 4) PostMessageW(i.hwnd, i.callback, MAKEWPARAM(p.x, p.y), MAKELPARAM(msg, i.id));
        else PostMessageW(i.hwnd, i.callback, i.id, msg);
    };
    send(WM_MOUSEMOVE);
    if (b == Qt::LeftButton) { send(WM_LBUTTONDOWN); send(WM_LBUTTONUP); if (i.version >= 4) send(NIN_SELECT); }
    if (b == Qt::MiddleButton) { send(WM_MBUTTONDOWN); send(WM_MBUTTONUP); }
    if (b == Qt::RightButton) { send(WM_RBUTTONDOWN); send(WM_RBUTTONUP); if (i.version >= 3) send(WM_CONTEXTMENU); }
}
}
