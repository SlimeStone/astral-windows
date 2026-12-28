// screenshot save|copysave|copy [output|area|active|screen]
// screenshot notify FILE [SUMMARY]
#include "tools.h"
#include <dwmapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <windowsx.h>
#include <algorithm>
#include <ctime>
#include <vector>

struct Shot { int w = 0, h = 0; std::vector<BYTE> px; };

static Shot grab(const RECT &r)
{
    Shot s;
    s.w = r.right - r.left; s.h = r.bottom - r.top;
    if (s.w <= 0 || s.h <= 0) return {};
    s.px.resize(size_t(s.w) * s.h * 4);
    const HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    const HBITMAP b = CreateCompatibleBitmap(screen, s.w, s.h);
    const HGDIOBJ old = SelectObject(dc, b);
    BitBlt(dc, 0, 0, s.w, s.h, screen, r.left, r.top, SRCCOPY | CAPTUREBLT);
    SelectObject(dc, old);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), s.w, -s.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    GetDIBits(dc, b, 0, UINT(s.h), s.px.data(), &bi, DIB_RGB_COLORS);
    for (size_t i = 3; i < s.px.size(); i += 4) s.px[i] = 255;
    DeleteObject(b); DeleteDC(dc); ReleaseDC(nullptr, screen);
    return s;
}
static bool save(const Shot &s, const std::wstring &file)
{
    IWICImagingFactory *f = nullptr; IWICStream *st = nullptr; IWICBitmapEncoder *e = nullptr; IWICBitmapFrameEncode *fr = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&f)))) return false;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    return SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) && SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e))
        && SUCCEEDED(e->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(e->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(UINT(s.w), UINT(s.h)))
        && SUCCEEDED(fr->SetPixelFormat(&fmt)) && SUCCEEDED(fr->WritePixels(UINT(s.h), UINT(s.w * 4), UINT(s.px.size()), const_cast<BYTE *>(s.px.data()))) && SUCCEEDED(fr->Commit()) && SUCCEEDED(e->Commit());
}
static Shot load(const std::wstring &file)
{
    Shot s;
    IWICImagingFactory *f = nullptr; IWICBitmapDecoder *d = nullptr; IWICBitmapFrameDecode *fr = nullptr; IWICFormatConverter *c = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&f)))) return s;
    UINT w = 0, h = 0;
    if (SUCCEEDED(f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &d)) && SUCCEEDED(d->GetFrame(0, &fr)) && SUCCEEDED(f->CreateFormatConverter(&c))
        && SUCCEEDED(c->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) && SUCCEEDED(c->GetSize(&w, &h))) {
        s.px.resize(size_t(w) * h * 4);
        if (SUCCEEDED(c->CopyPixels(nullptr, w * 4, UINT(s.px.size()), s.px.data()))) { s.w = int(w); s.h = int(h); }
    }
    return s;
}
// As a bitmap for everything, and as PNG for those who want it exactly.
void copyImage(const std::wstring &file)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const Shot s = load(file);
    if (!s.w) return;
    for (int i = 0; i < 20 && !OpenClipboard(nullptr); ++i) Sleep(25);
    EmptyClipboard();
    const HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + s.px.size());
    auto *p = static_cast<BYTE *>(GlobalLock(g));
    *reinterpret_cast<BITMAPINFOHEADER *>(p) = {sizeof(BITMAPINFOHEADER), s.w, s.h, 1, 32, BI_RGB, DWORD(s.px.size()), 0, 0, 0, 0};
    for (int y = 0; y < s.h; ++y) memcpy(p + sizeof(BITMAPINFOHEADER) + size_t(s.h - 1 - y) * s.w * 4, s.px.data() + size_t(y) * s.w * 4, size_t(s.w) * 4);
    GlobalUnlock(g);
    SetClipboardData(CF_DIB, g);
    const HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER n{};
    BYTE magic[4]{}; DWORD got = 0;
    if (f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &n) && ReadFile(f, magic, 4, &got, nullptr) && !memcmp(magic, "\x89PNG", 4)) {
        const HGLOBAL png = GlobalAlloc(GMEM_MOVEABLE, SIZE_T(n.QuadPart));
        SetFilePointer(f, 0, nullptr, FILE_BEGIN);
        ReadFile(f, GlobalLock(png), DWORD(n.QuadPart), &got, nullptr);
        GlobalUnlock(png);
        SetClipboardData(RegisterClipboardFormatW(L"PNG"), png);
    }
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    CloseClipboard();
}

// ── Picking an area on a frozen picture of the screens ──────────────────────
static struct Pick { Shot frozen; HBITMAP plain = nullptr, dim = nullptr; RECT all{}; POINT from{}, to{}; bool held = false, done = false; RECT snap{}; } P;
static RECT chosen()
{
    RECT r{std::min(P.from.x, P.to.x), std::min(P.from.y, P.to.y), std::max(P.from.x, P.to.x), std::max(P.from.y, P.to.y)};
    return r;
}
static RECT windowUnder(POINT p, HWND skip)
{
    struct Q { POINT p; HWND skip; RECT r; } q{p, skip, {}};
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto *q = reinterpret_cast<Q *>(l);
        RECT r; DWORD c = 0;
        if (h == q->skip || !IsWindowVisible(h) || IsIconic(h) || (GetWindowLongPtrW(h, GWL_EXSTYLE) & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW))) return TRUE;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &c, sizeof c);
        if (c || FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) || !PtInRect(&r, q->p)) return TRUE;
        q->r = r;
        return FALSE;
    }, LPARAM(&q));
    return q.r;
}
static LRESULT CALLBACK pickProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    const auto at = [&] { return POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; };
    switch (m) {
    case WM_LBUTTONDOWN: P.held = true; P.from = P.to = at(); SetCapture(h); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_MOUSEMOVE: {
        if (P.held) P.to = at();
        else { POINT s = at(); ClientToScreen(h, &s); P.snap = windowUnder(s, h); OffsetRect(&P.snap, -P.all.left, -P.all.top); }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP:
        ReleaseCapture();
        P.to = at();
        P.done = true;
        if (const RECT r = chosen(); r.right - r.left < 6 && r.bottom - r.top < 6) { P.from = {P.snap.left, P.snap.top}; P.to = {P.snap.right, P.snap.bottom}; } // a click takes the window
        PostQuitMessage(0);
        return 0;
    case WM_RBUTTONDOWN: PostQuitMessage(0); return 0;
    case WM_KEYDOWN: if (w == VK_ESCAPE) PostQuitMessage(0); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        const HDC dc = BeginPaint(h, &ps);
        const int W = P.all.right - P.all.left, H = P.all.bottom - P.all.top;
        const HDC buf = CreateCompatibleDC(dc), src = CreateCompatibleDC(dc);
        const HBITMAP bb = CreateCompatibleBitmap(dc, W, H);
        SelectObject(buf, bb);
        SelectObject(src, P.dim);
        BitBlt(buf, 0, 0, W, H, src, 0, 0, SRCCOPY);
        const RECT r = P.held ? chosen() : P.snap;
        if (r.right > r.left && r.bottom > r.top) {
            SelectObject(src, P.plain);
            BitBlt(buf, r.left, r.top, r.right - r.left, r.bottom - r.top, src, r.left, r.top, SRCCOPY);
            const HPEN pen = CreatePen(PS_SOLID, 2, RGB(0xff, 0x54, 0x49));
            SelectObject(buf, pen); SelectObject(buf, GetStockObject(NULL_BRUSH));
            Rectangle(buf, r.left - 1, r.top - 1, r.right + 2, r.bottom + 2);
            SetBkMode(buf, TRANSPARENT);
            SetTextColor(buf, RGB(0xf6, 0xe7, 0xe4));
            wchar_t t[64];
            const int n = wsprintfW(t, L"%d \x00d7 %d", int(r.right - r.left), int(r.bottom - r.top));
            const HFONT font = CreateFontW(-20, 0, 0, 0, FW_MEDIUM, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Adwaita Sans");
            SelectObject(buf, font);
            TextOutW(buf, r.left + 6, r.bottom + 8 < H - 30 ? r.bottom + 8 : r.bottom - 32, t, n);
            SelectObject(buf, GetStockObject(SYSTEM_FONT)); SelectObject(buf, GetStockObject(BLACK_PEN));
            DeleteObject(font); DeleteObject(pen);
        }
        BitBlt(dc, 0, 0, W, H, buf, 0, 0, SRCCOPY);
        DeleteDC(src); DeleteDC(buf); DeleteObject(bb);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
static Shot pick()
{
    P.all = {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
    P.all.right = P.all.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    P.all.bottom = P.all.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    P.frozen = grab(P.all);
    std::vector<BYTE> dark = P.frozen.px;
    for (size_t i = 0; i < dark.size(); ++i) if (i % 4 != 3) dark[i] = BYTE(dark[i] * 0.5);
    const HDC dc = GetDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), P.frozen.w, -P.frozen.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    P.plain = CreateDIBitmap(dc, &bi.bmiHeader, CBM_INIT, P.frozen.px.data(), &bi, DIB_RGB_COLORS);
    P.dim = CreateDIBitmap(dc, &bi.bmiHeader, CBM_INIT, dark.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    WNDCLASSW c{};
    c.lpfnWndProc = pickProc; c.hInstance = GetModuleHandleW(nullptr); c.lpszClassName = L"AstralPick"; c.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32515) /* IDC_CROSS */);
    RegisterClassW(&c);
    const HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, c.lpszClassName, L"", WS_POPUP | WS_VISIBLE, P.all.left, P.all.top, P.frozen.w, P.frozen.h, nullptr, nullptr, c.hInstance, nullptr);
    SetForegroundWindow(h);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    DestroyWindow(h);
    if (!P.done) return {};
    RECT r = chosen();
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top); r.right = std::min(LONG(P.frozen.w), r.right); r.bottom = std::min(LONG(P.frozen.h), r.bottom);
    Shot s;
    s.w = r.right - r.left; s.h = r.bottom - r.top;
    if (s.w < 2 || s.h < 2) return {};
    s.px.resize(size_t(s.w) * s.h * 4);
    for (int y = 0; y < s.h; ++y) memcpy(s.px.data() + size_t(y) * s.w * 4, P.frozen.px.data() + (size_t(y + r.top) * P.frozen.w + r.left) * 4, size_t(s.w) * 4);
    return s;
}

static std::string slash(std::string p) { std::replace(p.begin(), p.end(), '\\', '/'); return p; }
static int announce(const std::string &file, const std::string &dir, bool draft, const std::string &summary)
{
    const std::string f = "/" + slash(file), h = slash(home());
    std::string body = "On the clipboard \xc2\xb7 not saved yet";
    if (!draft) { body = slash(file); if (body.rfind(h, 0) == 0) body = "~" + body.substr(h.size()); }
    const std::string second = draft ? "{\"id\":\"save\",\"text\":\"Save\"},{\"id\":\"inline-reply\",\"text\":\"Name it\"}" : "{\"id\":\"copy\",\"text\":\"Copy\"},{\"id\":\"inline-reply\",\"text\":\"New name\"}";
    const std::string data = "{\"app\":\"Screenshot\",\"summary\":" + json(summary) + ",\"body\":" + json(body) + ",\"expire\":8000,\"actions\":[{\"id\":\"default\",\"text\":\"Edit\"},{\"id\":\"edit\",\"text\":\"Edit\"}," + second
        + "],\"hints\":{\"category\":\"x-quickshell.screenshot\",\"image-path\":" + json("file://" + f) + ",\"x-quickshell-file\":" + json(f) + ",\"x-quickshell-dir\":" + json("/" + slash(dir)) + ",\"x-quickshell-draft\":" + (draft ? "true" : "false") + "}}";
    return askHost("notify", {}, nullptr, data) ? 0 : 1;
}
int screenshot(const Args &a)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::string dir = env("SCREENSHOT_DIR");
    if (dir.empty()) dir = home() + "/Pictures/screenshots";
    dir = nativePath(dir);
    const std::string drafts = home() + "/.cache/quickshell/screenshots", how = a.empty() ? "" : a[0];
    if (how == "notify" && a.size() > 1) { const std::string f = nativePath(a[1]); return announce(f, dir, slash(f).rfind(slash(drafts), 0) == 0, a.size() > 2 ? a[2] : "Screenshot"); }
    if (how != "save" && how != "copy" && how != "copysave") { fputs("usage: screenshot save|copysave|copy [output|area|active|screen]\n", stderr); return 2; }
    const std::string what = a.size() > 1 ? a[1] : "output";
    Shot s;
    if (what == "area") s = pick();
    else {
        RECT r{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
        r.right = r.left + GetSystemMetrics(SM_CXVIRTUALSCREEN); r.bottom = r.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (what == "output") { POINT p; GetCursorPos(&p); MONITORINFO m{}; m.cbSize = sizeof m; GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY), &m); r = m.rcMonitor; }
        if (what == "active") DwmGetWindowAttribute(GetForegroundWindow(), DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r);
        s = grab(r);
    }
    if (!s.w) return 0;
    const std::string to = how == "copy" ? drafts : dir;
    std::wstring folder = wide(to);
    std::replace(folder.begin(), folder.end(), L'/', L'\\');
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    char name[64];
    const time_t now = time(nullptr);
    strftime(name, sizeof name, "/screenshot_%Y-%m-%d_%H-%M-%S", localtime(&now));
    std::string file = to + name + ".png";
    for (int i = 1; PathFileExistsW(wide(file).c_str()); ++i) file = to + name + "-" + std::to_string(i) + ".png";
    if (!save(s, wide(file))) return 1;
    if (how != "save") copyImage(wide(file));
    return announce(file, dir, how == "copy", how == "save" ? "Screenshot saved" : how == "copy" ? "Screenshot copied" : "Screenshot saved and copied");
}
