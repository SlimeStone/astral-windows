// AstralSetup.exe: one file that puts Astral on a PC.
//
// tools/installer.py joins this program and a zip of everything it installs.
// It checks the zip, unpacks it beside whatever is installed, swaps the two,
// and leaves the rest to tools/setup.py, as install.cmd does. Until the swap
// nothing on the PC has changed, so it can be cancelled.
//
//   AstralSetup.exe [--silent] [--autostart] [--no-admin] [--no-explorer] [--no-vscode] [--scale 1.6] [--reset]
//
// It needs nothing but Windows: the window is Win32 controls (so keyboards and
// screen readers work) painted with Direct2D.
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <bcrypt.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite_3.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using std::wstring;

// ── What to do ──────────────────────────────────────────────────────────────
struct Options {
    bool silent = false, autostart = false, admin = true, explorer = true, vscode = true;
    wstring more; // passed on as they are
};

static wstring env(const wchar_t *name)
{
    wchar_t b[32768];
    DWORD n = GetEnvironmentVariableW(name, b, 32768);
    return n && n < 32768 ? wstring(b, n) : wstring();
}
static fs::path root() { return fs::path(env(L"LOCALAPPDATA")) / L"Astral"; }
static bool there(const fs::path &p) { std::error_code e; return fs::exists(p, e); }

static wstring wide(const std::string &s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
static std::string narrow(const wstring &s)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string r(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), r.data(), n, nullptr, nullptr);
    return r;
}

struct Handle {
    HANDLE h = nullptr;
    Handle(HANDLE x = nullptr) : h(x == INVALID_HANDLE_VALUE ? nullptr : x) {}
    Handle(const Handle &) = delete;
    ~Handle() { close(); }
    void close() { if (h) CloseHandle(h); h = nullptr; }
    operator HANDLE() const { return h; }
};

// ── The work, on its own thread ─────────────────────────────────────────────
#pragma pack(push, 1)
struct Tail { // the last bytes of the finished file
    char magic[8];
    uint64_t size, entries;
    uint8_t sha256[32];
};
#pragma pack(pop)

struct Failure { wstring why; };
struct Cancelled {};

class Work {
public:
    std::atomic<double> progress{0};
    std::atomic<bool> cancel{false}, canCancel{true};
    std::function<void()> changed = [] {};
    fs::path logFile;
    bool noAdmin = false; // the administrator part was asked for and refused
    wstring without;      // parts that failed

    wstring status() { std::lock_guard l(m); return text; }

    // True when Astral is installed. Otherwise `error` says why, or is empty after a cancel.
    bool run(const Options &o)
    {
        try {
            all(o);
            return true;
        } catch (const Cancelled &) {
            error.clear();
        } catch (const Failure &f) {
            error = f.why;
        } catch (const std::exception &e) {
            error = L"Something unexpected went wrong: " + wide(e.what());
        }
        note(L"stopped: " + (error.empty() ? L"cancelled" : error));
        tidy();
        return false;
    }
    wstring error;

private:
    std::mutex m;
    wstring text;
    fs::path temp, fresh;
    HANDLE log = INVALID_HANDLE_VALUE;

    void say(const wstring &s, double p = -1)
    {
        { std::lock_guard l(m); text = s; }
        if (p >= 0)
            progress = p;
        note(s);
        changed();
    }
    void note(const wstring &s)
    {
        if (log == INVALID_HANDLE_VALUE)
            return;
        std::string b = narrow(s) + "\r\n";
        DWORD n;
        WriteFile(log, b.data(), DWORD(b.size()), &n, nullptr);
    }
    void stopIfAsked() { if (cancel && canCancel) throw Cancelled(); }

    void tidy()
    {
        std::error_code e;
        if (!temp.empty())
            fs::remove_all(temp, e);
        if (!fresh.empty())
            fs::remove_all(fresh, e);
        fs::remove(root(), e); // only if it's empty
        if (log != INVALID_HANDLE_VALUE)
            CloseHandle(log);
        log = INVALID_HANDLE_VALUE;
    }

    // Runs a program without a window and hands over its output line by line.
    DWORD command(const fs::path &exe, const wstring &args, const std::function<void(const wstring &)> &line)
    {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE r0, w0;
        if (!CreatePipe(&r0, &w0, &sa, 0))
            throw Failure{L"Windows couldn't start a program that setup needs."};
        Handle r(r0), w(w0), nul(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr));
        SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = nul;
        si.hStdOutput = si.hStdError = w;
        PROCESS_INFORMATION pi{};
        wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, temp.c_str(), &si, &pi))
            throw Failure{L"Couldn't start " + exe.filename().wstring() + L" (error " + std::to_wstring(GetLastError()) + L"). An antivirus program may have held it back."};
        w.close();
        Handle process(pi.hProcess), thread(pi.hThread);
        std::string got;
        char b[4096];
        // Peeks rather than reads: a program it leaves running could hold the pipe open.
        for (bool over = false;;) {
            DWORD have = 0, n = 0;
            if (PeekNamedPipe(r, nullptr, 0, nullptr, &have, nullptr) && have && ReadFile(r, b, sizeof b, &n, nullptr) && n) {
                got.append(b, n);
                for (size_t at; (at = got.find('\n')) != got.npos; got.erase(0, at + 1)) {
                    std::string l = got.substr(0, at);
                    while (!l.empty() && (l.back() == '\r' || l.back() == ' '))
                        l.pop_back();
                    if (!l.empty())
                        line(wide(l));
                }
                continue;
            }
            if (over)
                break;
            if (cancel && canCancel) {
                TerminateProcess(process, 1);
                WaitForSingleObject(process, 5000);
                throw Cancelled();
            }
            over = WaitForSingleObject(process, 25) == WAIT_OBJECT_0; // then once more for the rest
        }
        if (!got.empty())
            line(wide(got));
        DWORD code = 1;
        GetExitCodeProcess(process, &code);
        return code;
    }

    // Copies the zip out of this program, and checks it on the way.
    uint64_t takeOut(const fs::path &to)
    {
        const wchar_t *damaged = L"This setup file is damaged or incomplete. Download it again.";
        wchar_t self[32768];
        GetModuleFileNameW(nullptr, self, 32768);
        Handle in(CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        LARGE_INTEGER size{}, at{};
        Tail t{};
        DWORD n = 0;
        if (!in || !GetFileSizeEx(in, &size) || size.QuadPart < LONGLONG(sizeof t))
            throw Failure{damaged};
        at.QuadPart = size.QuadPart - LONGLONG(sizeof t);
        SetFilePointerEx(in, at, nullptr, FILE_BEGIN);
        if (!ReadFile(in, &t, sizeof t, &n, nullptr) || n != sizeof t || memcmp(t.magic, "ASTRALS1", 8) || t.size > uint64_t(at.QuadPart))
            throw Failure{damaged};
        at.QuadPart -= LONGLONG(t.size);
        SetFilePointerEx(in, at, nullptr, FILE_BEGIN);

        Handle out(CreateFileW(to.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr));
        if (!out)
            throw Failure{L"Couldn't write to the temporary folder " + temp.wstring() + L"."};
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0);
        std::vector<uint8_t> b(1 << 20);
        uint64_t done = 0;
        bool read = true, wrote = true;
        while (done < t.size && read && wrote && !cancel) {
            DWORD want = DWORD(std::min<uint64_t>(b.size(), t.size - done)), put = 0;
            read = ReadFile(in, b.data(), want, &n, nullptr) && n == want;
            if (!read)
                break;
            BCryptHashData(hash, b.data(), n, 0);
            wrote = WriteFile(out, b.data(), n, &put, nullptr) && put == n;
            done += n;
            progress = .1 * double(done) / double(t.size);
        }
        uint8_t sum[32]{};
        bool hashed = BCRYPT_SUCCESS(BCryptFinishHash(hash, sum, sizeof sum, 0));
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(alg, 0);
        stopIfAsked();
        if (!wrote)
            throw Failure{L"The disk is full, or the temporary folder can't be written to."};
        if (!read || !hashed || memcmp(sum, t.sha256, 32))
            throw Failure{damaged};
        return t.entries;
    }

    void all(const Options &o)
    {
        wchar_t tmp[MAX_PATH + 2];
        GetTempPathW(MAX_PATH + 1, tmp);
        fs::path base = tmp;
        logFile = base / L"AstralSetup.log";
        log = CreateFileW(logFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (env(L"LOCALAPPDATA").empty())
            throw Failure{L"Windows doesn't say where your programs go (LOCALAPPDATA isn't set)."};

        // The number Windows gives everyone, not the one it gives older programs.
        OSVERSIONINFOW v{};
        v.dwOSVersionInfoSize = sizeof v;
        if (auto f = reinterpret_cast<LONG(WINAPI *)(OSVERSIONINFOW *)>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll"), "RtlGetVersion"))))
            f(&v);
        if (v.dwBuildNumber < 19041)
            throw Failure{L"Astral needs Windows 10 version 2004 or later, or Windows 11."};
        std::error_code e;
        fs::create_directories(root(), e);
        if (e)
            throw Failure{L"Couldn't make the folder " + root().wstring() + L"."};
        ULARGE_INTEGER room{};
        if (GetDiskFreeSpaceExW(root().c_str(), &room, nullptr, nullptr) && room.QuadPart < 1200ull << 20)
            throw Failure{L"There isn't enough room: Astral needs about 1.2 GB free while it installs."};

        for (int i = 0; temp.empty(); i++) { // a folder nobody else made
            fs::path p = base / (L"AstralSetup-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64() + i));
            if (CreateDirectoryW(p.c_str(), nullptr))
                temp = p;
            else if (i > 20)
                throw Failure{L"Couldn't write to the temporary folder " + base.wstring() + L"."};
        }
        say(L"Checking the download", 0);
        const fs::path zip = temp / L"astral.zip";
        const double entries = double(std::max<uint64_t>(1, takeOut(zip)));

        say(L"Unpacking", .1);
        wchar_t sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        const fs::path tar = fs::path(sys) / L"tar.exe";
        fresh = root() / (L"new-" + std::to_wstring(GetCurrentProcessId()));
        fs::remove_all(fresh, e);
        fs::create_directories(fresh, e);
        double seen = 0;
        auto unpack = [&](const fs::path &to, const wchar_t *what) {
            wstring last;
            DWORD code = command(tar, L"-xvf \"" + zip.wstring() + L"\" -C \"" + to.wstring() + L"\" " + what, [&](const wstring &l) {
                if (l.starts_with(L"x "))
                    progress = .1 + .65 * std::min(1., ++seen / entries);
                else
                    note(last = l);
            });
            if (code)
                throw Failure{L"Couldn't unpack Astral. " + last};
        };
        unpack(fresh, L"app");
        unpack(temp, L"home system themes");
        DeleteFileW(zip.c_str());
        const fs::path app = root() / L"app", neu = fresh / L"app";
        for (auto p : {neu / L"astral.exe", neu / L"setup.py", neu / L"python" / L"python.exe", temp / L"home", temp / L"system", temp / L"themes"})
            if (!there(p))
                throw Failure{L"A part went missing while unpacking: " + p.filename().wstring() + L". An antivirus program may have held it back."};
        stopIfAsked();

        canCancel = false; // from here on it changes the PC
        auto python = [&](const wstring &args, const std::function<void(const wstring &)> &line) {
            return command(app / L"python" / L"python.exe", L"-X utf8 -u \"" + (app / L"setup.py").wstring() + L"\" " + args, line);
        };
        if (there(app)) {
            say(L"Closing the version you have", .76);
            if (there(app / L"setup.py") && there(app / L"python" / L"python.exe"))
                python(L"stop", [&](const wstring &l) { note(l); });
        }
        // The old one steps aside in one move, so there is always a whole one to go back to.
        const fs::path old = fresh / L"old";
        auto move = [](const fs::path &a, const fs::path &b) {
            for (int i = 0; i < 20; i++, Sleep(250)) // a virus scanner may still be reading it
                if (MoveFileExW(a.c_str(), b.c_str(), 0))
                    return true;
            return false;
        };
        if (there(app) && !move(app, old))
            throw Failure{L"Something still uses the installed version. Sign out of Windows and back in, then run setup again."};
        if (!move(neu, app)) {
            if (there(old))
                move(old, app);
            throw Failure{L"Couldn't put the new version in " + app.wstring() + L"."};
        }
        fs::remove_all(fresh, e);

        say(L"Putting the desktop's files in place", .8);
        bool done = false, asking = false;
        wstring last, args = L"install \"" + temp.wstring() + L"\" --no-start" + (o.autostart ? L"" : L" --no-autostart") + (o.admin ? L"" : L" --no-admin")
            + (o.explorer ? L"" : L" --no-explorer") + (o.vscode ? L"" : L" --no-vscode") + o.more;
        DWORD code = python(args, [&](const wstring &l) {
            wstring s = l.substr(std::min(l.find_first_not_of(L' '), l.size()));
            last = s;
            if (s.starts_with(L"Done.")) {
                done = true;
                if (auto at = s.find(L"Without: "); at != s.npos)
                    without = s.substr(at + 9, s.find_last_not_of(L'.') + 1 - at - 9);
            }
            if (s.find(L"administrator part left out") != s.npos)
                noAdmin = true;
            progress = progress + (.98 - progress) * .16;
            // Its own notes are for the log; people get the few that matter.
            const std::pair<const wchar_t *, const wchar_t *> steps[] = {
                {L" files", L"Adding themes"}, {L" themes", L"Adding fonts"}, {L"fonts for", L"Drawing the pointer"}, {L"comet pointer", L"Adding Astral to the Start menu"},
                {L"Start menu", o.explorer ? L"Changing folder icons" : o.vscode ? L"Setting up VS Code" : L"Mixing the colours"},
                {L"folder icons", o.vscode ? L"Setting up VS Code" : L"Mixing the colours"}, {L"VS Code", L"Mixing the colours"},
                {L"ask for an administrator", L"Windows is asking for an administrator"}};
            asking = s.find(L"ask for an administrator") != s.npos;
            note(l);
            for (auto &[in, out] : steps)
                if (s.find(in) != s.npos && (asking || s.find(L"sk for an") == s.npos)) {
                    say(asking ? L"Windows is asking for an administrator" : out);
                    break;
                }
        });
        note(L"setup.py ended with " + std::to_wstring(code));
        if (!done)
            throw Failure{L"Setup stopped before the end. " + last + L"\n\nIt's safe to run it again."};
        say(L"Cleaning up", .99);
        tidy();
        progress = 1;
        changed();
    }
};

// ── The window ──────────────────────────────────────────────────────────────
static D2D1_COLOR_F rgb(uint32_t c, float a = 1) { return D2D1::ColorF(c, a); }
constexpr uint32_t Bg = 0x120A0A, Lowest = 0x0E0707, High = 0x321D1D, Text = 0xF6E7E4, Soft = 0xDCC3BF, Line = 0x6B4744, Primary = 0xFF5449, Ink = 0x2B0002, Tertiary = 0xFFA45C;
constexpr int Width = 860, Height = 560, Left = 320; // before scaling
enum { ClosePage = 1, Main = 10, Second, Heading = 20, Body, Note, Opt = 30 };
enum { WM_WORK = WM_APP + 1, WM_DONE };
enum Page { Welcome, Working, Ready, Failed };

struct Option { wstring title, about; bool *value; HWND h; };

struct Window {
    HINSTANCE inst;
    Options opt;
    Work work;
    std::thread thread;
    HWND h = nullptr, sky = nullptr, heading = nullptr, body = nullptr, note = nullptr, main = nullptr, second = nullptr;
    std::vector<Option> options;
    Page page = Welcome;
    bool update = false, installed = false;
    double shown = 0, angle = -128, lit = 0; // what the star shows; follows the work smoothly
    LARGE_INTEGER freq{}, then{};
    HWND hot = nullptr;

    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory5> dw;
    ComPtr<IDWriteFontCollection1> fonts;
    ComPtr<ID2D1DCRenderTarget> dc;
    ComPtr<ID2D1HwndRenderTarget> skyRt;
    ComPtr<ITaskbarList3> taskbar;

    float scale() const { return float(GetDpiForWindow(h)) / 96.f; }

    // Orbitron and Adwaita Sans travel inside the program; Windows' own font stands in.
    void loadFonts()
    {
        ComPtr<IDWriteInMemoryFontFileLoader> loader;
        ComPtr<IDWriteFontSetBuilder1> set;
        if (FAILED(dw->CreateInMemoryFontFileLoader(&loader)) || FAILED(dw->RegisterFontFileLoader(loader.Get())) || FAILED(dw->CreateFontSetBuilder(&set)))
            return;
        for (int id : {101, 102, 103}) {
            HRSRC r = FindResourceW(inst, MAKEINTRESOURCEW(id), RT_RCDATA);
            ComPtr<IDWriteFontFile> file;
            if (r && SUCCEEDED(loader->CreateInMemoryFontFileReference(dw.Get(), LockResource(LoadResource(inst, r)), SizeofResource(inst, r), nullptr, &file)))
                set->AddFontFile(file.Get());
        }
        ComPtr<IDWriteFontSet> all;
        if (SUCCEEDED(set->CreateFontSet(&all)))
            dw->CreateFontCollectionFromFontSet(all.Get(), &fonts);
    }

    ComPtr<IDWriteTextLayout> layout(const wstring &s, float size, bool bold, float w, float ht, bool title = false)
    {
        ComPtr<IDWriteTextFormat> f;
        const wchar_t *name = title ? L"Orbitron" : L"Adwaita Sans";
        UINT32 at;
        BOOL have = FALSE;
        if (fonts)
            fonts->FindFamilyName(name, &at, &have);
        dw->CreateTextFormat(have ? name : L"Segoe UI", have ? fonts.Get() : nullptr, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en", &f);
        ComPtr<IDWriteTextLayout> l;
        dw->CreateTextLayout(s.c_str(), UINT32(s.size()), f.Get(), w, ht, &l);
        return l;
    }
    static void text(ID2D1RenderTarget *t, IDWriteTextLayout *l, float x, float y, D2D1_COLOR_F c)
    {
        ComPtr<ID2D1SolidColorBrush> b;
        t->CreateSolidColorBrush(c, &b);
        t->DrawTextLayout({x, y}, l, b.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
    }

    // Paints one control through Direct2D.
    template <class F> void paint(HDC hdc, HWND c, F draw)
    {
        RECT r;
        GetClientRect(c, &r);
        if (!dc) {
            auto p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            if (FAILED(d2d->CreateDCRenderTarget(&p, &dc)))
                return;
        }
        if (FAILED(dc->BindDC(hdc, &r)))
            return;
        float s = scale();
        dc->SetDpi(96 * s, 96 * s);
        dc->BeginDraw();
        dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        dc->Clear(rgb(Bg));
        draw(dc.Get(), float(r.right) / s, float(r.bottom) / s);
        if (dc->EndDraw() == D2DERR_RECREATE_TARGET)
            dc.Reset();
    }

    static wstring caption(HWND c)
    {
        wstring s(GetWindowTextLengthW(c), 0);
        GetWindowTextW(c, s.data(), int(s.size()) + 1);
        return s;
    }

    void drawText(const DRAWITEMSTRUCT *d)
    {
        paint(d->hDC, d->hwndItem, [&](ID2D1RenderTarget *t, float w, float ht) {
            wstring s = caption(d->hwndItem);
            bool big = d->CtlID == Heading;
            auto l = layout(s, big ? 28 : d->CtlID == Body ? 15 : 12.5f, false, w, ht, big);
            if (!big)
                l->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, d->CtlID == Body ? 23 : 18, d->CtlID == Body ? 17 : 13.5f);
            if (d->CtlID == Note)
                l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR);
            text(t, l.Get(), 0, 0, rgb(big ? Text : Soft, d->CtlID == Note ? .72f : 1));
        });
    }

    void drawButton(const NMCUSTOMDRAW *n)
    {
        HWND c = n->hdr.hwndFrom;
        const LRESULT st = SendMessageW(c, BM_GETSTATE, 0, 0);
        const bool down = st & BST_PUSHED, over = hot == c, on = IsWindowEnabled(c);
        const bool ring = (GetFocus() == c) && !(SendMessageW(c, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
        paint(n->hdc, c, [&](ID2D1RenderTarget *t, float w, float ht) {
            ComPtr<ID2D1SolidColorBrush> b;
            t->CreateSolidColorBrush(rgb(Text), &b);
            auto o = std::find_if(options.begin(), options.end(), [&](auto &x) { return x.h == c; });
            if (o == options.end()) {
                const bool first = c == main;
                auto r = D2D1::RoundedRect({2, 2, w - 2, ht - 2}, (ht - 4) / 2, (ht - 4) / 2);
                b->SetColor(first ? rgb(down ? 0xE0463C : over ? 0xFF6B61 : Primary, on ? 1 : .35f) : rgb(over || down ? 0x412828 : High, on ? 1 : .5f));
                t->FillRoundedRectangle(r, b.Get());
                if (ring) {
                    b->SetColor(rgb(Text));
                    t->DrawRoundedRectangle(D2D1::RoundedRect({1, 1, w - 1, ht - 1}, (ht - 2) / 2, (ht - 2) / 2), b.Get(), 2);
                }
                auto l = layout(caption(c), 14.5f, true, w, ht);
                l->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                text(t, l.Get(), 0, 0, rgb(first ? Ink : Text, on ? 1 : .5f));
                return;
            }
            const bool ticked = SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED;
            text(t, layout(o->title, 15, false, w - 70, 22).Get(), 6, 5, rgb(Text));
            text(t, layout(o->about, 12.5f, false, w - 70, 20).Get(), 6, 26, rgb(Soft, .72f));
            const float x = w - 50, y = ht / 2 - 13;
            auto r = D2D1::RoundedRect({x, y, x + 46, y + 26}, 13, 13);
            b->SetColor(ticked ? rgb(over ? 0xFF6B61 : Primary) : rgb(High));
            t->FillRoundedRectangle(r, b.Get());
            if (!ticked) {
                b->SetColor(rgb(over ? Soft : Line));
                t->DrawRoundedRectangle(D2D1::RoundedRect({x + .75f, y + .75f, x + 45.25f, y + 25.25f}, 12.25f, 12.25f), b.Get(), 1.5f);
            }
            b->SetColor(ticked ? rgb(Ink) : rgb(Soft));
            t->FillEllipse(D2D1::Ellipse({ticked ? x + 33 : x + 13, y + 13}, ticked ? 9 : 7, ticked ? 9 : 7), b.Get());
            if (ring) {
                b->SetColor(rgb(Text));
                t->DrawRoundedRectangle(D2D1::RoundedRect({1, 1, w - 1, ht - 1}, 10, 10), b.Get(), 2);
            }
        });
    }

    // The star: dark at first, lit by the work, with a planet running round it.
    void drawSky()
    {
        RECT rc;
        GetClientRect(sky, &rc);
        if (!skyRt) {
            if (FAILED(d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(), D2D1::HwndRenderTargetProperties(sky, {UINT32(rc.right), UINT32(rc.bottom)}), &skyRt)))
                return;
        }
        ID2D1HwndRenderTarget *t = skyRt.Get();
        const float s = scale(), w = float(rc.right) / s, cx = w / 2, cy = 252;
        t->SetDpi(96 * s, 96 * s);
        t->BeginDraw();
        t->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        t->Clear(rgb(Bg));
        ComPtr<ID2D1SolidColorBrush> b;
        t->CreateSolidColorBrush(rgb(Text), &b);
        auto radial = [&](D2D1_POINT_2F c, D2D1_POINT_2F off, float r, std::initializer_list<D2D1_GRADIENT_STOP> g) {
            ComPtr<ID2D1GradientStopCollection> stops;
            ComPtr<ID2D1RadialGradientBrush> brush;
            t->CreateGradientStopCollection(g.begin(), UINT32(g.size()), &stops);
            t->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(c, off, r, r), stops.Get(), &brush);
            return brush;
        };
        uint32_t seed = 7;
        auto random = [&] { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / float(1 << 24); };
        for (int i = 0; i < 46; i++) { // the same sky every time
            float x = random() * w, y = random() * Height, size = .5f + random() * .8f;
            b->SetColor(rgb(Text, .1f + random() * .3f));
            t->FillEllipse(D2D1::Ellipse({x, y}, size, size), b.Get());
        }
        const float L = float(lit);
        const D2D1_POINT_2F c{cx, cy};
        auto glow = radial(c, {}, cx, {{0, rgb(Primary, .42f * L)}, {.4f, rgb(Primary, .2f * L)}, {.7f, rgb(Primary, .06f * L)}, {1, rgb(Primary, 0)}});
        t->FillEllipse(D2D1::Ellipse(c, cx, cx), glow.Get());
        b->SetColor(rgb(Text, .09f));
        t->DrawEllipse(D2D1::Ellipse(c, 115, 115), b.Get(), 1);
        b->SetColor(rgb(Text, .14f));
        t->DrawEllipse(D2D1::Ellipse(c, 96, 96), b.Get(), 1.5f);

        // While it works, the planet's path is the progress; otherwise it just travels.
        const bool measuring = page == Working || page == Ready;
        const double from = measuring ? -90 : angle - 100, sweep = measuring ? 360 * shown : 100;
        const int parts = std::max(1, int(sweep / 2));
        auto point = [&](double deg) { double a = deg * 3.14159265358979 / 180; return D2D1_POINT_2F{cx + 96 * float(cos(a)), cy + 96 * float(sin(a))}; };
        if (measuring && shown > .999) {
            b->SetColor(rgb(Primary));
            t->DrawEllipse(D2D1::Ellipse(c, 96, 96), b.Get(), 3);
        } else if (measuring) {
            ComPtr<ID2D1PathGeometry> path;
            ComPtr<ID2D1GeometrySink> sink;
            d2d->CreatePathGeometry(&path);
            path->Open(&sink);
            sink->BeginFigure(point(from), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(point(from + sweep), {96, 96}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, sweep > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            b->SetColor(rgb(Primary));
            t->DrawGeometry(path.Get(), b.Get(), 3);
        } else
            for (int i = 0; i < parts; i++) {
                float k = float(i + 1) / float(parts);
                b->SetColor(rgb(Tertiary, k * .45f));
                t->DrawLine(point(from + sweep * i / parts), point(from + sweep * (i + 1) / parts), b.Get(), 3);
            }
        const auto planet = point(from + sweep);
        b->SetColor(rgb(Lowest));
        t->FillEllipse(D2D1::Ellipse(planet, 8, 8), b.Get());
        b->SetColor(rgb(page == Failed ? Soft : Tertiary));
        t->FillEllipse(D2D1::Ellipse(planet, 5, 5), b.Get());

        b->SetColor(rgb(0x271616));
        t->FillEllipse(D2D1::Ellipse(c, 70, 70), b.Get());
        b->SetColor(rgb(Text, .16f));
        t->DrawEllipse(D2D1::Ellipse(c, 69.5f, 69.5f), b.Get(), 1);
        auto star = radial({cx, cy}, {-22, -32}, 100, {{0, rgb(0xFFC48F, L)}, {.45f, rgb(Primary, L)}, {1, rgb(0x742621, L)}});
        t->FillEllipse(D2D1::Ellipse(c, 70, 70), star.Get());

        ComPtr<ID2D1StrokeStyle> round;
        d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &round);
        auto stroke = [&](std::initializer_list<D2D1_POINT_2F> p) {
            for (auto i = p.begin(); i + 1 != p.end(); ++i)
                t->DrawLine({cx + i[0].x, cy + i[0].y}, {cx + i[1].x, cy + i[1].y}, b.Get(), 5, round.Get());
        };
        b->SetColor(L > .5f ? rgb(Ink) : rgb(Soft));
        if (page == Working) {
            auto l = layout(std::to_wstring(int(shown * 100)) + L"%", 27, true, 140, 60, true);
            l->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            text(t, l.Get(), cx - 70, cy - 30, L > .5f ? rgb(Ink) : rgb(Text));
        } else if (page == Ready) {
            stroke({{-22, 1}, {-6, 17}, {23, -14}});
        } else if (page == Failed) {
            stroke({{-15, -15}, {15, 15}});
            stroke({{15, -15}, {-15, 15}});
        } else {
            stroke({{0, -25}, {0, 9}});
            stroke({{-14, -4}, {0, 10}, {14, -4}});
            stroke({{-22, 24}, {22, 24}});
        }
        auto name = layout(L"ASTRAL", 21, false, 220, 40, true);
        ComPtr<IDWriteTextLayout1> wideName;
        if (SUCCEEDED(name.As(&wideName)))
            wideName->SetCharacterSpacing(0, 4, 0, {0, 6});
        text(t, name.Get(), 34, 30, rgb(Text));
        if (t->EndDraw() == D2DERR_RECREATE_TARGET)
            skyRt.Reset();
    }

    void tick()
    {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        const double dt = std::min(.1, double(now.QuadPart - then.QuadPart) / double(freq.QuadPart));
        then = now;
        BOOL moves = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0);
        const double target = page == Working ? work.progress.load() : page == Ready ? 1 : 0;
        const double wantLit = page == Welcome ? 0 : page == Failed ? 0 : .3 + .7 * target;
        const double was = shown, wasLit = lit;
        const double k = moves ? 1 - std::exp(-dt * 5) : 1;
        shown += (target - shown) * k;
        lit += (wantLit - lit) * k;
        if (std::abs(target - shown) < .0005) shown = target;
        if (std::abs(wantLit - lit) < .002) lit = wantLit;
        const bool travels = moves && page == Welcome && GetForegroundWindow() == h;
        if (travels)
            angle = std::fmod(angle + 13 * dt, 360);
        if (travels || was != shown || wasLit != lit)
            InvalidateRect(sky, nullptr, FALSE);
    }

    void put(HWND c, const wstring &s)
    {
        if (caption(c) == s)
            return;
        SetWindowTextW(c, s.c_str());
        InvalidateRect(c, nullptr, FALSE);
    }

    void show(Page p)
    {
        page = p;
        const bool first = p == Welcome;
        for (auto &o : options)
            ShowWindow(o.h, first ? SW_SHOW : SW_HIDE);
        EnableWindow(main, TRUE);
        EnableWindow(second, TRUE);
        ShowWindow(main, p == Working ? SW_HIDE : SW_SHOW);
        switch (p) {
        case Welcome:
            put(heading, update ? L"Update Astral" : L"Install Astral");
            put(body, update ? L"Your themes and settings are kept. If Astral is on, it closes first and Windows comes back." : L"A whole desktop for Windows, with its own bar, launcher, tiled windows and 17 themes. You turn it on and off in Astral Control.");
            put(note, L"Takes about 1 GB. Uninstalling puts back what it changes.");
            put(main, update ? L"Update" : L"Install");
            put(second, L"Cancel");
            break;
        case Working:
            put(heading, update ? L"Updating" : L"Installing");
            put(body, L"Starting");
            put(note, L"This takes a minute or two.");
            put(second, L"Cancel");
            break;
        case Ready: {
            put(heading, L"Astral is ready");
            put(body, L"Turn it on and pick a theme in Astral Control. You'll find it in the Start menu too.\n\nWhile it's on, Super+M gives you Windows back at any moment. Super is the Windows key.");
            wstring n;
            if (work.noAdmin)
                n = L"The administrator part was left out: Super+L, drive icons and the sign-in picture. Run setup again to add it.";
            if (!work.without.empty())
                n += (n.empty() ? L"" : L"\n") + (L"These parts didn't work: " + work.without + L". The rest is fine. Details are in " + work.logFile.wstring());
            put(note, n.empty() ? L"To remove it: Windows Settings, Apps, Astral desktop." : n);
            put(main, L"Open Astral Control");
            put(second, L"Close");
            break;
        }
        case Failed:
            put(heading, update ? L"Not updated" : L"Not installed");
            put(body, work.error);
            put(note, L"The details are in " + work.logFile.wstring());
            put(main, L"Show details");
            put(second, L"Close");
            break;
        }
        place();
        if (p != Working)
            SetFocus(main);
        else
            SetFocus(second);
        SendMessageW(h, DM_SETDEFID, p == Working ? Second : Main, 0);
        InvalidateRect(sky, nullptr, FALSE);
    }

    void place()
    {
        const float s = scale();
        auto at = [&](HWND c, float x, float y, float w, float ht) { SetWindowPos(c, nullptr, int(lround(x * s)), int(lround(y * s)), int(lround(w * s)), int(lround(ht * s)), SWP_NOZORDER | SWP_NOACTIVATE); InvalidateRect(c, nullptr, FALSE); };
        const float x = Left + 34, w = Width - x - 40;
        at(sky, 0, 0, Left, Height);
        if (skyRt) {
            RECT r;
            GetClientRect(sky, &r);
            skyRt->Resize(D2D1::SizeU(UINT32(r.right), UINT32(r.bottom)));
        }
        at(heading, x, 44, w, 42);
        at(body, x, 98, w, page == Welcome ? 72 : page == Ready ? 130 : 220);
        float y = 178;
        for (auto &o : options) {
            at(o.h, x - 6, y, w + 8, 52);
            y += 58;
        }
        at(note, x, page == Welcome ? 420 : 330, w, page == Welcome ? 58 : 148);
        const float mw = page == Ready ? 190 : page == Failed ? 140 : 120;
        at(second, x + w - (page == Working ? 0 : mw + 10) - 104, 496, 104, 42);
        at(main, x + w - mw, 496, mw, 42);
    }

    void start()
    {
        for (auto &o : options)
            *o.value = SendMessageW(o.h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        show(Working);
        work.changed = [this] { PostMessageW(h, WM_WORK, 0, 0); };
        thread = std::thread([this] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            bool ok = work.run(opt);
            CoUninitialize();
            PostMessageW(h, WM_DONE, ok, 0);
        });
    }

    void stop() // Cancel, Close or the window's own X
    {
        if (page != Working) {
            DestroyWindow(h);
        } else if (work.canCancel) {
            work.cancel = true;
            EnableWindow(second, FALSE);
            put(body, L"Stopping");
        }
    }

    LRESULT message(UINT m, WPARAM w, LPARAM l)
    {
        switch (m) {
        case WM_ERASEBKGND: {
            RECT r;
            GetClientRect(h, &r);
            SetDCBrushColor(HDC(w), RGB(0x12, 0x0A, 0x0A));
            FillRect(HDC(w), &r, HBRUSH(GetStockObject(DC_BRUSH)));
            return 1;
        }
        case WM_DRAWITEM:
            if (auto d = reinterpret_cast<DRAWITEMSTRUCT *>(l); d->hwndItem == sky)
                drawSky();
            else
                drawText(d);
            return TRUE;
        case WM_NOTIFY: {
            auto n = reinterpret_cast<NMHDR *>(l);
            if (n->code == NM_CUSTOMDRAW && (n->idFrom == Main || n->idFrom == Second || n->idFrom >= Opt)) {
                auto d = reinterpret_cast<NMCUSTOMDRAW *>(l);
                if (d->dwDrawStage == CDDS_PREERASE || d->dwDrawStage == CDDS_PREPAINT) {
                    drawButton(d);
                    return CDRF_SKIPDEFAULT;
                }
            } else if (n->code == BCN_HOTITEMCHANGE) {
                hot = reinterpret_cast<NMBCHOTITEM *>(l)->dwFlags & HICF_ENTERING ? n->hwndFrom : nullptr;
                InvalidateRect(n->hwndFrom, nullptr, FALSE);
            }
            break;
        }
        case WM_COMMAND:
            if (HIWORD(w) != BN_CLICKED)
                break;
            if (LOWORD(w) == Second || LOWORD(w) == IDCANCEL) {
                stop();
            } else if (LOWORD(w) == Main) {
                if (page == Welcome) {
                    start();
                } else if (page == Ready) {
                    // By way of Explorer, so that it runs as you even if setup runs as an administrator.
                    ShellExecuteW(h, L"open", L"explorer.exe", (L"\"" + (root() / L"app" / L"astral-control.exe").wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
                    DestroyWindow(h);
                } else if (page == Failed) {
                    ShellExecuteW(h, L"open", L"notepad.exe", (L"\"" + work.logFile.wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
                }
            }
            return 0;
        case WM_WORK:
            if (page == Working && !work.cancel)
                put(body, work.status());
            EnableWindow(second, work.canCancel && !work.cancel);
            return 0;
        case WM_DONE:
            thread.join();
            if (taskbar)
                taskbar->SetProgressState(h, TBPF_NOPROGRESS);
            installed = w;
            if (!w && work.error.empty()) {
                DestroyWindow(h);
                return 0;
            }
            show(w ? Ready : Failed);
            if (GetForegroundWindow() != h) {
                FLASHWINFO f{sizeof f, h, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0};
                FlashWindowEx(&f);
            }
            return 0;
        case WM_TIMER:
            tick();
            if (page == Working && taskbar)
                taskbar->SetProgressValue(h, ULONGLONG(shown * 1000), 1000);
            return 0;
        case WM_DPICHANGED: {
            auto r = reinterpret_cast<RECT *>(l);
            SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            place();
            return 0;
        }
        case WM_CLOSE:
            stop();
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefDlgProcW(h, m, w, l);
    }

    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        auto self = reinterpret_cast<Window *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (m == WM_NCCREATE) {
            self = static_cast<Window *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
            SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(self));
            self->h = h;
        }
        return self ? self->message(m, w, l) : DefWindowProcW(h, m, w, l);
    }

    int run()
    {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()))
            || FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), reinterpret_cast<IUnknown **>(dw.GetAddressOf())))) {
            MessageBoxW(nullptr, L"Astral needs Windows 10 version 2004 or later, or Windows 11.", L"Astral Setup", MB_ICONERROR);
            return 1;
        }
        loadFonts();
        INITCOMMONCONTROLSEX ic{sizeof ic, ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&ic);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = proc;
        wc.cbWndExtra = DLGWINDOWEXTRA; // DefDlgProc keeps the focus and the default button
        wc.hInstance = inst;
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"AstralSetup";
        RegisterClassExW(&wc);

        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
        POINT p;
        GetCursorPos(&p);
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY), &mi);
        CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, L"Astral Setup", style, mi.rcWork.left + 40, mi.rcWork.top + 40, 100, 100, nullptr, nullptr, inst, this);
        BOOL dark = TRUE;
        DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
        COLORREF bar = RGB(0x12, 0x0A, 0x0A);
        DwmSetWindowAttribute(h, 35, &bar, sizeof bar); // the title bar's colour, on Windows 11
        const UINT dpi = GetDpiForWindow(h);
        RECT r{0, 0, MulDiv(Width, int(dpi), 96), MulDiv(Height, int(dpi), 96)};
        AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
        const int w = r.right - r.left, ht = r.bottom - r.top;
        SetWindowPos(h, nullptr, (mi.rcWork.left + mi.rcWork.right - w) / 2, std::max(mi.rcWork.top, (mi.rcWork.top + mi.rcWork.bottom - ht) / 2), w, ht, SWP_NOZORDER | SWP_NOACTIVATE);

        auto make = [&](const wchar_t *cls, const wstring &s, DWORD st, int id) { return CreateWindowExW(0, cls, s.c_str(), WS_CHILD | WS_VISIBLE | st, 0, 0, 0, 0, h, HMENU(INT_PTR(id)), inst, nullptr); };
        sky = make(L"STATIC", L"Astral", SS_OWNERDRAW, 0);
        heading = make(L"STATIC", L"", SS_OWNERDRAW | SS_NOPREFIX, Heading);
        body = make(L"STATIC", L"", SS_OWNERDRAW | SS_NOPREFIX, Body);
        const fs::path code = fs::path(L"Microsoft VS Code") / L"bin" / L"code.cmd";
        const bool vscode = there(fs::path(env(L"LOCALAPPDATA")) / L"Programs" / code) || there(fs::path(env(L"ProgramFiles")) / code);
        options = {{L"Start with Windows", L"Astral comes on as soon as you sign in", &opt.autostart, nullptr},
                   {L"Folder icons", L"Astral's icons in Windows' own Explorer", &opt.explorer, nullptr},
                   {L"Super+L, drive icons, sign-in picture", L"Windows asks for an administrator once", &opt.admin, nullptr}};
        if (vscode)
            options.push_back({L"Theme VS Code", L"Colours, icons and font that follow the wallpaper", &opt.vscode, nullptr});
        int id = Opt;
        for (auto &o : options) {
            o.h = make(L"BUTTON", o.title + L". " + o.about, BS_AUTOCHECKBOX | WS_TABSTOP, id++);
            SendMessageW(o.h, BM_SETCHECK, *o.value ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        note = make(L"STATIC", L"", SS_OWNERDRAW | SS_NOPREFIX, Note);
        second = make(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, Second);
        main = make(L"BUTTON", L"", BS_DEFPUSHBUTTON | WS_TABSTOP, Main);
        CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar));
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&then);
        show(Welcome);
        ShowWindow(h, SW_SHOW);
        SetForegroundWindow(h);
        SetTimer(h, 1, 16, nullptr);
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0)
            if (!IsDialogMessageW(h, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        if (thread.joinable())
            thread.join();
        return installed ? 0 : 1;
    }
};

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int)
{
    SetDllDirectoryW(L""); // nothing is loaded from the Downloads folder it's run from
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    Window win;
    win.inst = inst;
    Options &o = win.opt;
    win.update = there(root() / L"app" / L"astral.exe");
    if (win.update) // as it is now
        o.autostart = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Astral", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    int n = 0;
    wchar_t **a = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; i < n; i++) {
        wstring s = a[i];
        if (s == L"--silent" || s == L"/S") o.silent = true;
        else if (s == L"--autostart") o.autostart = true;
        else if (s == L"--no-autostart") o.autostart = false;
        else if (s == L"--no-admin") o.admin = false;
        else if (s == L"--no-explorer") o.explorer = false;
        else if (s == L"--no-vscode") o.vscode = false;
        else if (s == L"--reset") o.more += L" --reset";
        else if (s == L"--scale" && i + 1 < n && wcstod(a[i + 1], nullptr) > 0) o.more += L" --scale " + std::to_wstring(wcstod(a[++i], nullptr));
        else {
            if (!o.silent)
                MessageBoxW(nullptr, L"AstralSetup.exe [--silent] [--autostart] [--no-admin] [--no-explorer] [--no-vscode] [--scale 1.6] [--reset]", L"Astral Setup", MB_ICONINFORMATION);
            return 2;
        }
    }
    LocalFree(a);

    Handle one(CreateMutexW(nullptr, FALSE, L"Local\\AstralSetup"));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND w = FindWindowW(L"AstralSetup", nullptr); w && !o.silent)
            SetForegroundWindow(w);
        return 3;
    }
    if (o.silent)
        return win.work.run(o) ? 0 : 1;
    return win.run();
}
