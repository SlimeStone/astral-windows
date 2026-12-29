// The commands the shell and its scripts call, for Windows: one program that
// goes by many names (nmcli.exe, qs.exe, notify-send.exe, …).
#include "tools.h"
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>

std::wstring wide(const std::string &s)
{
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
std::string utf8(const std::wstring &w)
{
    std::string s(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    return s;
}
std::string env(const char *name)
{
    wchar_t b[4096];
    const DWORD n = GetEnvironmentVariableW(wide(name).c_str(), b, 4096);
    return n && n < 4096 ? utf8(b) : std::string();
}
std::string json(const std::string &s)
{
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
        else if (c < 32) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += char(c);
    }
    return o + '"';
}
std::string unjson(const std::string &r, const char *key)
{
    const size_t at = r.find("\"" + std::string(key) + "\":\"");
    if (at == std::string::npos) return {};
    std::string o;
    for (size_t i = at + strlen(key) + 4; i < r.size() && r[i] != '"'; ++i) {
        if (r[i] != '\\') { o += r[i]; continue; }
        const char c = r[++i];
        if (c == 'n') o += '\n'; else if (c == 't') o += '\t'; else if (c == 'r') o += '\r'; else if (c == 'b') o += '\b'; else if (c == 'f') o += '\f';
        else if (c == 'u') {
            std::wstring w(1, wchar_t(strtoul(r.substr(i + 1, 4).c_str(), nullptr, 16)));
            i += 4;
            if (w[0] >= 0xD800 && w[0] < 0xDC00 && r.compare(i + 1, 2, "\\u") == 0) { w += wchar_t(strtoul(r.substr(i + 3, 4).c_str(), nullptr, 16)); i += 6; }
            o += utf8(w);
        } else o += c;
    }
    return o;
}
bool askHost(const std::string &what, const Args &args, std::string *out, const std::string &data)
{
    std::string who = env("ASTRAL_INSTANCE");
    if (who.empty()) for (char c : env("USERNAME")) if (isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') who += c;
    const std::wstring name = wide("\\\\.\\pipe\\astral-" + who + "-shell");
    HANDLE p = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 20 && p == INVALID_HANDLE_VALUE; ++i) {
        p = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (p == INVALID_HANDLE_VALUE) { if (GetLastError() != ERROR_PIPE_BUSY) return false; WaitNamedPipeW(name.c_str(), 500); }
    }
    if (p == INVALID_HANDLE_VALUE) return false;
    std::string q = "{\"do\":" + json(what) + ",\"args\":[";
    for (size_t i = 0; i < args.size(); ++i) q += (i ? "," : "") + json(args[i]);
    q += "]" + (data.empty() ? "" : ",\"data\":" + data) + "}\n";
    DWORD n = 0;
    WriteFile(p, q.data(), DWORD(q.size()), &n, nullptr);
    std::string reply; char b[8192];
    while (ReadFile(p, b, sizeof b, &n, nullptr) && n) { reply.append(b, n); if (reply.back() == '\n') break; }
    CloseHandle(p);
    if (out) *out = unjson(reply, "out");
    return reply.find("\"ok\":true") != std::string::npos;
}
std::string home() { const std::string h = env("HOME"); return h.empty() ? env("USERPROFILE") : h; }
std::string nativePath(std::string p)
{
    if (p.rfind("file://", 0) == 0) p = p.substr(7);
    if (p == "~" || p.rfind("~/", 0) == 0) p = home() + p.substr(1);
    if (p.size() > 2 && p[0] == '/' && isalpha(static_cast<unsigned char>(p[1])) && p[2] == ':') p = p.substr(1);
    if (p == "/tmp" || p.rfind("/tmp/", 0) == 0) p = env("TEMP") + p.substr(4);
    return p;
}
static void print(const std::string &s) { fwrite(s.data(), 1, s.size(), stdout); if (!s.empty() && s.back() != '\n') fputc('\n', stdout); }
static std::string input() { return {std::istreambuf_iterator<char>(std::cin.rdbuf()), {}}; }

static std::wstring quoted(const std::wstring &a) // CommandLineToArgvW's rules
{
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring o = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++slashes; continue; }
        if (c == L'"') o.append(slashes * 2 + 1, L'\\'); else o.append(slashes, L'\\');
        slashes = 0;
        o += c;
    }
    return o.append(slashes * 2, L'\\') + L'"';
}
static std::wstring binDir() { wchar_t b[MAX_PATH * 2]; GetModuleFileNameW(nullptr, b, MAX_PATH * 2); PathRemoveFileSpecW(b); return b; }
static int run(const std::wstring &program, const Args &args, bool wait, DWORD flags = 0)
{
    std::wstring cmd = quoted(program);
    for (const auto &a : args) cmd += L" " + quoted(wide(a));
    STARTUPINFOW si{}; si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, wait, flags, nullptr, nullptr, &si, &pi)) return 127;
    DWORD code = 0;
    if (wait) { WaitForSingleObject(pi.hProcess, INFINITE); GetExitCodeProcess(pi.hProcess, &code); }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return int(code);
}
static bool shellOpen(const std::string &what, const std::string &params = {})
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    AllowSetForegroundWindow(ASFW_ANY);
    return INT_PTR(ShellExecuteW(nullptr, L"open", wide(what).c_str(), params.empty() ? nullptr : wide(params).c_str(), nullptr, SW_SHOWNORMAL)) > 32;
}
// A quiet child's output (winget).
static std::string capture(const std::wstring &cmdline)
{
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE r, w;
    CreatePipe(&r, &w, &sa, 0);
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = w; si.hStdError = w;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdline;
    std::string out;
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(w);
        char b[4096]; DWORD n;
        while (ReadFile(r, b, sizeof b, &n, nullptr) && n) out.append(b, n);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    } else CloseHandle(w);
    CloseHandle(r);
    return out;
}

// ── Processes ───────────────────────────────────────────────────────────────
static std::vector<std::pair<DWORD, std::string>> processes()
{
    std::vector<std::pair<DWORD, std::string>> l;
    const HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{}; e.dwSize = sizeof e;
    for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e)) {
        std::string n = utf8(e.szExeFile);
        if (n.size() > 4 && !_stricmp(n.c_str() + n.size() - 4, ".exe")) n.resize(n.size() - 4);
        l.emplace_back(e.th32ProcessID, n);
    }
    CloseHandle(s);
    return l;
}
HANDLE parentProcess()
{
    const HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{}; e.dwSize = sizeof e;
    HANDLE p = nullptr;
    for (BOOL ok = Process32FirstW(s, &e); ok && !p; ok = Process32NextW(s, &e))
        if (e.th32ProcessID == GetCurrentProcessId()) { p = OpenProcess(SYNCHRONIZE, FALSE, e.th32ParentProcessID); break; }
    CloseHandle(s);
    return p;
}
static int byName(const Args &a, bool kill)
{
    bool exact = false, any = false;
    std::string name;
    for (const auto &x : a) { if (x == "-x") exact = true; else if (x[0] != '-') name = x; }
    for (const auto &[pid, n] : processes()) {
        if (pid == GetCurrentProcessId() || (exact ? _stricmp(n.c_str(), name.c_str()) != 0 : !StrStrIA(n.c_str(), name.c_str()))) continue;
        any = true;
        if (!kill) printf("%lu\n", pid);
        else if (const HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) { TerminateProcess(p, 0); CloseHandle(p); }
    }
    return any ? 0 : 1;
}

// ── Notifications ───────────────────────────────────────────────────────────
static int notifySend(const Args &a)
{
    std::map<std::string, std::string> o;
    std::string hints, actions;
    std::vector<std::string> text;
    bool printId = false;
    const std::map<std::string, std::string> longs = {{"--app-name", "-a"}, {"--icon", "-i"}, {"--urgency", "-u"}, {"--expire-time", "-t"}, {"--hint", "-h"}, {"--replace-id", "-r"}, {"--action", "-A"}, {"--category", "-c"}};
    for (size_t i = 0; i < a.size(); ++i) {
        std::string k = a[i], v;
        if (k == "-p" || k == "--print-id") { printId = true; continue; }
        if (k == "-e" || k == "--transient" || k == "-w" || k == "--wait") continue;
        if (k == "--") { text.insert(text.end(), a.begin() + long(i) + 1, a.end()); break; }
        const size_t eq = k.rfind("--", 0) == 0 ? k.find('=') : std::string::npos;
        if (eq != std::string::npos) { v = k.substr(eq + 1); k.resize(eq); }
        if (longs.count(k)) k = longs.at(k);
        if (k.size() == 2 && k[0] == '-' && strchr("aiuthrAc", k[1])) {
            if (eq == std::string::npos && i + 1 < a.size()) v = a[++i];
            if (k == "-h") {
                const size_t p = v.find(':'), q = v.find(':', p + 1);
                if (q != std::string::npos) {
                    const std::string type = v.substr(0, p), val = v.substr(q + 1);
                    hints += (hints.empty() ? "" : ",") + json(v.substr(p + 1, q - p - 1)) + ":" + (type == "string" ? json(val) : val.empty() ? "0" : val);
                }
            } else if (k == "-A") {
                const size_t p = v.find('=');
                actions += (actions.empty() ? "" : ",") + ("{\"id\":" + json(v.substr(0, p)) + ",\"text\":" + json(p == std::string::npos ? v : v.substr(p + 1)) + "}");
            } else o[k] = v;
        } else text.push_back(a[i]);
    }
    const std::string u = o["-u"];
    const std::string data = "{\"app\":" + json(o["-a"].empty() ? "notify-send" : o["-a"]) + ",\"icon\":" + json(o["-i"]) + ",\"summary\":" + json(text.empty() ? "" : text[0]) + ",\"body\":" + json(text.size() > 1 ? text[1] : "")
        + ",\"urgency\":" + (u == "low" ? "0" : u == "critical" ? "2" : "1") + ",\"expire\":" + std::to_string(atoi(o["-t"].c_str())) + ",\"replaces\":" + std::to_string(atoi(o["-r"].c_str()))
        + ",\"hints\":{" + hints + "},\"actions\":[" + actions + "]}";
    std::string id;
    const bool ok = askHost("notify", {}, &id, data);
    if (printId) print(id);
    return ok ? 0 : 1;
}

// ── The clipboard ───────────────────────────────────────────────────────────
static bool openClip() { for (int i = 0; i < 20; ++i) { if (OpenClipboard(nullptr)) return true; Sleep(25); } return false; }
static void put(UINT format, const void *d, size_t n)
{
    const HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n);
    memcpy(GlobalLock(g), d, n);
    GlobalUnlock(g);
    if (!SetClipboardData(format, g)) GlobalFree(g);
}
static int wlCopy(const Args &a)
{
    std::string type; std::vector<std::string> words;
    for (size_t i = 0; i < a.size(); ++i) {
        if ((a[i] == "-t" || a[i] == "--type") && i + 1 < a.size()) type = a[++i];
        else if (a[i] == "-c" || a[i] == "--clear") { if (openClip()) { EmptyClipboard(); CloseClipboard(); } return 0; }
        else if (a[i][0] == '-' && a[i].size() > 1 && words.empty()) continue;
        else words.push_back(a[i]);
    }
    std::string d;
    if (words.empty()) d = input(); else for (size_t i = 0; i < words.size(); ++i) d += (i ? " " : "") + words[i];
    const bool image = type.rfind("image/", 0) == 0 || d.rfind("\x89PNG", 0) == 0 || d.rfind("\xff\xd8\xff", 0) == 0;
    if (image) {
        wchar_t dir[MAX_PATH], file[MAX_PATH];
        GetTempPathW(MAX_PATH, dir);
        GetTempFileNameW(dir, L"clp", 0, file);
        { std::ofstream f(file, std::ios::binary); f.write(d.data(), std::streamsize(d.size())); }
        copyImage(file);
        DeleteFileW(file);
        return 0;
    }
    if (!openClip()) return 1;
    EmptyClipboard();
    const std::wstring w = wide(d);
    put(CF_UNICODETEXT, w.c_str(), (w.size() + 1) * 2);
    CloseClipboard();
    return 0;
}
static int wlPaste(const Args &a)
{
    if (!openClip()) return 1;
    const UINT png = RegisterClipboardFormatW(L"PNG");
    const bool types = std::find(a.begin(), a.end(), "-l") != a.end() || std::find(a.begin(), a.end(), "--list-types") != a.end();
    int rc = 1;
    if (types) {
        if (IsClipboardFormatAvailable(png)) puts("image/png");
        if (IsClipboardFormatAvailable(CF_UNICODETEXT)) puts("text/plain;charset=utf-8");
        rc = 0;
    } else if (const HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        print(utf8(static_cast<const wchar_t *>(GlobalLock(h))));
        GlobalUnlock(h);
        rc = 0;
    } else if (const HANDLE p = GetClipboardData(png)) {
        _setmode(_fileno(stdout), _O_BINARY);
        fwrite(GlobalLock(p), 1, GlobalSize(p), stdout);
        GlobalUnlock(p);
        rc = 0;
    }
    CloseClipboard();
    return rc;
}
// The history the shell keeps in ~/.cache/astral/clip: <id>.txt and <id>.png,
// and index, newest last, with "id\tpreview" lines.
static int cliphist(const Args &a)
{
    const std::string dir = home() + "/.cache/astral/clip/";
    std::vector<std::string> lines;
    { std::ifstream f(wide(dir + "index").c_str()); for (std::string l; std::getline(f, l);) if (!l.empty()) lines.push_back(l); }
    const std::string cmd = a.empty() ? "" : a[0];
    _setmode(_fileno(stdout), _O_BINARY);
    if (cmd == "list") {
        for (auto it = lines.rbegin(); it != lines.rend(); ++it) print(*it);
    } else if (cmd == "decode") {
        const std::string id = a.size() > 1 ? a[1] : input();
        const std::string n = std::to_string(atoll(id.c_str()));
        for (const char *ext : {".png", ".txt"}) {
            std::ifstream f(wide(dir + n + ext).c_str(), std::ios::binary);
            if (!f) continue;
            const std::string d{std::istreambuf_iterator<char>(f), {}};
            fwrite(d.data(), 1, d.size(), stdout);
            return 0;
        }
        return 1;
    } else if (cmd == "wipe" || cmd == "delete") {
        std::set<std::string> drop;
        if (cmd == "delete") { std::istringstream s(input()); for (std::string l; std::getline(s, l);) drop.insert(std::to_string(atoll(l.c_str()))); }
        std::ofstream f(wide(dir + "index").c_str(), std::ios::binary | std::ios::trunc);
        for (const auto &l : lines) {
            const std::string id = l.substr(0, l.find('\t'));
            if (cmd == "delete" && !drop.count(id)) { f << l << '\n'; continue; }
            DeleteFileW(wide(dir + id + ".txt").c_str());
            DeleteFileW(wide(dir + id + ".png").c_str());
        }
    }
    return 0;
}

// ── Updates ─────────────────────────────────────────────────────────────────
// winget's table as checkupdates prints it: "name old -> new".
static int checkUpdates()
{
    std::istringstream s(capture(L"winget.exe upgrade --include-unknown --accept-source-agreements --disable-interactivity"));
    std::wstring head;
    std::vector<size_t> cols;
    int n = 0;
    for (std::string l; std::getline(s, l);) {
        if (const size_t cr = l.find_last_of('\r'); cr != std::string::npos && cr + 1 < l.size()) l = l.substr(cr + 1); // its spinner
        while (!l.empty() && l.back() == '\r') l.pop_back();
        const std::wstring w = wide(l);
        if (w.rfind(L"---", 0) == 0) { // columns start where the header's words do
            for (size_t i = 0; i < head.size(); ++i) if (head[i] != L' ' && (i == 0 || (head[i - 1] == L' '))) cols.push_back(i);
            continue;
        }
        if (cols.size() < 4) { head = w; continue; }
        if (w.size() <= cols[3]) break; // the closing line
        const auto cell = [&](size_t i) { std::wstring c = w.substr(cols[i], i + 1 < cols.size() ? cols[i + 1] - cols[i] : std::wstring::npos); while (!c.empty() && c.back() == L' ') c.pop_back(); return c; };
        std::wstring id = cell(1), was = cell(2), now = cell(3);
        if (id.empty() || now.empty() || id.find(L' ') != std::wstring::npos) continue;
        for (auto *c : {&was, &now}) for (auto &ch : *c) if (ch == L' ') ch = L'_';
        printf("%s %s -> %s\n", utf8(id).c_str(), utf8(was).c_str(), utf8(now).c_str());
        ++n;
    }
    return n ? 0 : 2; // as checkupdates: 2, nothing to do
}

// ── The rest ────────────────────────────────────────────────────────────────
static int link(const Args &a)
{
    std::vector<std::string> p;
    for (const auto &x : a) if (x[0] != '-') p.push_back(nativePath(x));
    if (p.size() < 2) return 1;
    std::wstring from = wide(p[0]), to = wide(p[1]);
    for (auto *s : {&from, &to}) std::replace(s->begin(), s->end(), L'/', L'\\');
    if (PathIsDirectoryW(to.c_str())) return 1;
    // Links need rights on Windows. A copy looks the same to the shell, and
    // a note beside it says what it stands for (see readlink).
    if (PathIsDirectoryW(from.c_str())) DeleteFileW(to.c_str());
    else if (!CopyFileW(from.c_str(), to.c_str(), FALSE)) { fprintf(stderr, "ln: %s: error %lu\n", p[0].c_str(), GetLastError()); return 1; }
    else { // a new time stamp, so whoever watches the file notices
        const HANDLE h = CreateFileW(to.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        FILETIME t; GetSystemTimeAsFileTime(&t);
        SetFileTime(h, nullptr, nullptr, &t);
        CloseHandle(h);
    }
    std::ofstream(( to + L".link").c_str(), std::ios::binary | std::ios::trunc) << p[0] << '\n';
    return 0;
}
static int readLink(const Args &a)
{
    std::string p;
    bool full = false;
    for (const auto &x : a) { if (x == "-f") full = true; else if (x[0] != '-') p = nativePath(x); }
    if (p == "/etc/localtime") { print("/usr/share/zoneinfo/" + env("TZ_IANA")); return 0; }
    std::ifstream f(wide(p + ".link").c_str());
    std::string to;
    if (f && std::getline(f, to)) { print(to.size() > 1 && to[1] == ':' ? "/" + to : to); return 0; } // QML's way of writing it
    if (full && PathFileExistsW(wide(p).c_str())) { print(p.size() > 1 && p[1] == ':' ? "/" + p : p); return 0; }
    return 1;
}
static int zenity(const Args &a)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool folder = false, save = false;
    std::wstring title;
    for (const auto &x : a) { if (x == "--directory") folder = true; if (x == "--save") save = true; if (x.rfind("--title=", 0) == 0) title = wide(x.substr(8)); }
    IFileDialog *d = nullptr;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return 1;
    if (folder) d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    if (!title.empty()) d->SetTitle(title.c_str());
    int rc = 1;
    IShellItem *i = nullptr; PWSTR s = nullptr;
    if (SUCCEEDED(d->Show(nullptr)) && SUCCEEDED(d->GetResult(&i)) && SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &s))) {
        std::string p = utf8(s);
        std::replace(p.begin(), p.end(), '\\', '/');
        print("/" + p);
        rc = 0;
    }
    return rc;
}
static int terminal(const Args &a)
{
    Args cmd;
    for (size_t i = 0; i < a.size(); ++i) {
        if (cmd.empty() && (a[i] == "--hold" || a[i] == "-e")) continue;
        if (cmd.empty() && a[i].rfind("--", 0) == 0) { if (a[i].find('=') == std::string::npos && i + 1 < a.size()) ++i; continue; }
        cmd.push_back(a[i]);
    }
    std::string p = "-w new new-tab --profile Astral";
    if (!cmd.empty()) {
        if (cmd[0] == "sh" || cmd[0] == "bash") cmd.insert(cmd.begin(), utf8(binDir()) + "\\busybox.exe");
        p += " --";
        for (const auto &c : cmd) { std::string q = utf8(quoted(wide(c))); for (size_t i = 0; (i = q.find(';', i)) != std::string::npos; i += 2) q.replace(i, 1, "\\;"); p += " " + q; }
    }
    if (shellOpen("wt.exe", p)) return 0;
    return shellOpen("powershell.exe") ? 0 : 1;
}
static int media(const Args &a)
{
    std::string cmd, player;
    Args rest;
    for (size_t i = 0; i < a.size(); ++i) {
        if ((a[i] == "-p" || a[i] == "--player") && i + 1 < a.size()) player = a[++i];
        else if (cmd.empty()) cmd = a[i]; else rest.push_back(a[i]);
    }
    if (cmd == "play-pause") cmd = "toggle";
    std::string out;
    if (cmd == "status") { askHost("media", {"list"}, &out); puts(out.find("\"state\":1") != std::string::npos ? "Playing" : out.find("\"state\":2") != std::string::npos ? "Paused" : "Stopped"); return 0; }
    return askHost("media", {cmd, rest.empty() ? "" : rest[0]}, &out) ? 0 : 1;
}
static int diskUse()
{
    ULARGE_INTEGER avail, total, left;
    if (!GetDiskFreeSpaceExW(wide(env("SystemDrive") + "\\").c_str(), &avail, &total, &left)) return 1;
    const double used = double(total.QuadPart - left.QuadPart), reach = used + double(avail.QuadPart);
    printf("Use%%\n%3d%%\n", int(reach > 0 ? used * 100 / reach + 0.999 : 0));
    return 0;
}
static int rfkill(const Args &a)
{
    std::string wifi, bt;
    if (!a.empty() && (a[0] == "block" || a[0] == "unblock")) {
        const std::string on = a[0] == "unblock" ? "on" : "off", which = a.size() > 1 ? a[1] : "all";
        if (which == "all" || which == "wlan" || which == "wifi") askHost("radio", {"wifi", on}, nullptr);
        if (which == "all" || which == "bluetooth") askHost("radio", {"bluetooth", on}, nullptr);
        return 0;
    }
    askHost("radio", {"wifi"}, &wifi);
    askHost("radio", {"bluetooth"}, &bt);
    std::string out = "{\"rfkilldevices\":[";
    int id = 0;
    for (const auto &[kind, r] : {std::pair<std::string, std::string>{"wlan", wifi}, {"bluetooth", bt}}) {
        if (r.find("\"present\":true") == std::string::npos) continue;
        out += (id ? "," : "") + ("{\"id\":" + std::to_string(id) + ",\"type\":\"" + kind + "\",\"device\":\"" + kind + "\",\"soft\":\"" + (r.find("\"on\":true") != std::string::npos ? "unblocked" : "blocked") + "\",\"hard\":\"unblocked\"}");
        ++id;
    }
    print(out + "]}");
    return 0;
}

int wmain(int argc, wchar_t **argv)
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::string me = utf8(PathFindFileNameW(argv[0]));
    if (me.size() > 4 && !_stricmp(me.c_str() + me.size() - 4, ".exe")) me.resize(me.size() - 4);
    Args a;
    for (int i = 1; i < argc; ++i) a.push_back(utf8(argv[i]));
    if (me == "astral-tool") { // astral-tool <name> args…
        if (a.empty()) { puts("usage: astral-tool <command> [args]"); return 2; }
        me = a[0];
        a.erase(a.begin());
    }
    const auto first = [&] { return a.empty() ? std::string() : a[0]; };
    const auto say = [&](const std::string &what, const Args &args) { std::string o; const bool ok = askHost(what, args, &o); if (!o.empty()) print(o); return ok ? 0 : 1; };

    if (me == "qs" || me == "quickshell") {
        if (first() == "ipc") {
            Args r(a.begin() + 1, a.end());
            while (r.size() > 1 && (r[0] == "-p" || r[0] == "-c" || r[0] == "--pid")) r.erase(r.begin(), r.begin() + 2);
            std::string o;
            const bool ok = askHost("ipc", r, &o);
            if (!o.empty()) print(o); else if (!ok) fputs("No running instances\n", stderr);
            return ok ? 0 : 255;
        }
        if (first() == "kill") return say("quit", {});
        Args r;
        for (size_t i = 0; i < a.size(); ++i) { if ((a[i] == "-p" || a[i] == "--path") && i + 1 < a.size()) { r.push_back("-p"); r.push_back(nativePath(a[++i])); } }
        return run(binDir() + L"\\..\\astral.exe", r, true);
    }
    if (me == "hyprctl") { std::string o; const bool ok = askHost("hyprctl", a, &o); if (!o.empty()) print(o); return ok ? 0 : 1; }
    if (me == "windows") { // for bug reports: every shown window, topmost first
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        EnumWindows([](HWND h, LPARAM all) -> BOOL {
            if (!all && !IsWindowVisible(h)) return TRUE;
            wchar_t c[64] = L"", t[80] = L""; RECT r; DWORD pid = 0;
            GetClassNameW(h, c, 64); GetWindowTextW(h, t, 80); GetWindowRect(h, &r); GetWindowThreadProcessId(h, &pid);
            BYTE alpha = 255; DWORD how = 0; GetLayeredWindowAttributes(h, nullptr, &alpha, &how);
            printf("%p a%-3d pid %-5lu %5ld,%-5ld %4ldx%-4ld style %08lx ex %08lx %s \"%s\"%s\n", static_cast<void *>(h), int(alpha), pid, r.left, r.top, r.right - r.left, r.bottom - r.top, DWORD(GetWindowLongW(h, GWL_STYLE)), DWORD(GetWindowLongW(h, GWL_EXSTYLE)), utf8(c).c_str(), utf8(t).c_str(), IsWindowVisible(h) ? "" : " (hidden)");
            return TRUE;
        }, first() == "all");
        return 0;
    }
    if (me == "shortcut" && a.size() > 3) { // FILE.lnk PROGRAM ARGUMENTS ICON (the installer's)
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IShellLinkW *l = nullptr; IPersistFile *f = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&l));
        if (FAILED(hr)) return 1;
        std::wstring dir = wide(a[1]);
        l->SetPath(dir.c_str()); l->SetArguments(wide(a[2]).c_str()); l->SetIconLocation(wide(a[3]).c_str(), 0);
        PathRemoveFileSpecW(dir.data()); l->SetWorkingDirectory(dir.c_str());
        hr = l->QueryInterface(IID_PPV_ARGS(&f));
        if (SUCCEEDED(hr)) hr = f->Save(wide(a[0]).c_str(), TRUE);
        return SUCCEEDED(hr) ? 0 : 1;
    }
    if (me == "snapshot") return say("snapshot", {a.empty() ? home() + "/astral-snapshot.png" : a[0]});
    if (me == "nmcli") return nmcli(a);
    if (me == "cava") return cava(a);
    if (me == "wf-recorder" || me == "screenrecord") return screenrecord(a);
    if (me == "screenshot") return screenshot(a);
    if (me == "notify-send") return notifySend(a);
    if (me == "wl-copy") return wlCopy(a);
    if (me == "wl-paste") return wlPaste(a);
    if (me == "cliphist") return cliphist(a);
    if (me == "pgrep") return byName(a, false);
    if ((me == "pkill" || me == "killall") && !a.empty() && a.back() == "wf-recorder") return screenrecord({"stop"}); // it has a file to finish
    if (me == "pkill" || me == "killall") return byName(a, true);
    if (me == "kill") {
        for (const auto &x : a) if (isdigit(static_cast<unsigned char>(x[0]))) if (const HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, strtoul(x.c_str(), nullptr, 10))) { TerminateProcess(p, 0); CloseHandle(p); }
        return 0;
    }
    if (me == "df") return diskUse();
    if (me == "rfkill") return rfkill(a);
    if (me == "ln") return link(a);
    if (me == "readlink") return readLink(a);
    if (me == "zenity" || me == "kdialog") return zenity(a);
    if (me == "playerctl") return media(a);
    if (me == "checkupdates") return checkUpdates();
    if (me == "wpctl") {
        if (first() == "set-volume" && a.size() > 2) return say("audio", {"volume", a[2]});
        if (first() == "set-mute" && a.size() > 2) return say("audio", {"mute", a[2]});
        return 0;
    }
    if (me == "brightnessctl") {
        for (size_t i = 0; i < a.size(); ++i) if ((a[i] == "set" || a[i] == "s") && i + 1 < a.size()) return say("brightness", {a[i + 1]});
        return say("brightness", {});
    }
    if (me == "systemctl") {
        const std::map<std::string, std::string> how = {{"poweroff", "shutdown"}, {"reboot", "reboot"}, {"suspend", "suspend"}, {"hibernate", "hibernate"}, {"suspend-then-hibernate", "suspend"}};
        for (const auto &x : a) if (how.count(x)) return say("leave", {how.at(x)});
        return a.size() && a[0] == "is-active" ? 3 : 0;
    }
    if (me == "loginctl") return say("leave", {first().find("lock") != std::string::npos ? "lock" : "logoff"});
    if (me == "xdg-open" || me == "gio" || me == "nautilus") {
        std::string t;
        for (const auto &x : a) if (x[0] != '-' && x != "open") t = x;
        const auto files = [](const std::string &dir) { return run(binDir() + L"\\..\\files.exe", dir.empty() ? Args{} : Args{dir}, false, DETACHED_PROCESS); };
        if (t.empty()) return files({});
        if (t.find("://") == std::string::npos || t.rfind("file://", 0) == 0) { t = nativePath(t); if (PathIsDirectoryW(wide(t).c_str())) return files(t); std::replace(t.begin(), t.end(), '/', '\\'); }
        return shellOpen(t) ? 0 : 4;
    }
    if (me == "kitty") return terminal(a);
    if (me == "brave-origin" || me == "brave") { std::string p; for (const auto &x : a) p += utf8(quoted(wide(x))) + " "; return shellOpen("brave.exe", p) || shellOpen("https://duckduckgo.com") ? 0 : 1; }
    if (me == "t3code") return say("launch-name", {"T3 Code"});
    if (me == "astral-launch") return say("launch", {first()});
    if (me == "yay" || me == "paru") {
        if (first().rfind("-Q", 0) == 0) return 1; // checkupdates has them all
        return run(L"winget.exe", {"upgrade", "--all", "--include-unknown", "--accept-source-agreements", "--accept-package-agreements"}, true);
    }
    if (me == "hyprsunset") { if (const HANDLE p = parentProcess()) WaitForSingleObject(p, INFINITE); return 0; }
    if (me == "matugen") { // the real one looks for its settings in AppData
        if (std::find(a.begin(), a.end(), "-c") == a.end() && std::find(a.begin(), a.end(), "--config") == a.end()) { a.push_back("-c"); a.push_back(nativePath("~/.config/matugen/config.toml")); }
        return run(binDir() + L"\\matugen-core.exe", a, true);
    }
    if (me == "nice" || me == "ionice") {
        size_t i = 0;
        while (i < a.size() && a[i][0] == '-') i += a[i] == "-n" || a[i] == "-c" ? 2 : 1;
        if (i >= a.size()) return 0;
        // As the shell itself finds programs (resolveCommand): our Python, and
        // scripts by their first line.
        std::string what = a[i], first;
        Args rest(a.begin() + long(i) + 1, a.end());
        if (std::ifstream f(wide(nativePath(what)).c_str()); f && std::getline(f, first) && first.rfind("#!", 0) == 0) {
            rest.insert(rest.begin(), nativePath(what));
            what = first.find("python") != std::string::npos ? "python3" : "sh";
        }
        return run(what == "python3" || what == "python" ? binDir() + L"\\..\\python\\python.exe" : wide(what), rest, true, IDLE_PRIORITY_CLASS);
    }
    // pactl, faillock, setsid…: nothing to do, and nothing wrong.
    if (me == "setsid" && !a.empty()) return run(wide(a[0] == "-f" && a.size() > 1 ? a[1] : a[0]), Args(a.begin() + (a[0] == "-f" ? 2 : 1), a.end()), false, DETACHED_PROCESS);
    return 0;
}
