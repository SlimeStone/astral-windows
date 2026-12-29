// Windows' own look and its own interface: put away while the shell runs, and
// given back when it stops.
//
// What was there before is written to ~/.cache/astral/windows.json ahead of
// the first change, so the guard, the next start or the uninstaller can undo
// it too, whatever became of this process.
#include "win.h"
#include "platform.h"
#include "paths.h"
#include <shellapi.h>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>
#include <atomic>
#include <mutex>
#include <thread>

#ifndef SPI_GETWINARRANGING
#define SPI_GETWINARRANGING 0x0082
#define SPI_SETWINARRANGING 0x0083
#endif
#define SPI_SETCURSORSIZE 0x2029 // what the pointer size slider in Settings calls

namespace {
const QString PERSONALIZE = "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
const QString DWM = "Software\\Microsoft\\Windows\\DWM";
const QString ACCENT = "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";
const QString DESKTOP = "Control Panel\\Desktop";
const QString CURSORS = "Control Panel\\Cursors";

// ── What Windows had ────────────────────────────────────────────────────────
QString stateFile() { return paths::cacheDir() + "/astral/windows.json"; }
QJsonObject readObject(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
bool writeState(const QJsonObject &o)
{
    if (o.isEmpty()) return !QFile::exists(stateFile()) || QFile::remove(stateFile());
    QDir().mkpath(QFileInfo(stateFile()).path());
    QSaveFile f(stateFile());
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(o).toJson());
    return f.commit();
}
const wchar_t *w(const QString &s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }

struct Value { DWORD type = REG_NONE; QByteArray data; };
bool readValue(const QString &key, const QString &name, Value *v)
{
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, w(key), w(name), RRF_RT_ANY | RRF_NOEXPAND, &v->type, nullptr, &size) != ERROR_SUCCESS) return false;
    v->data.resize(size);
    if (RegGetValueW(HKEY_CURRENT_USER, w(key), w(name), RRF_RT_ANY | RRF_NOEXPAND, &v->type, v->data.data(), &size) != ERROR_SUCCESS) return false;
    v->data.resize(size);
    return true;
}
void writeValue(const QString &key, const QString &name, const Value &v)
{
    RegSetKeyValueW(HKEY_CURRENT_USER, w(key), w(name), v.type, v.data.constData(), DWORD(v.data.size()));
}
Value number(DWORD n) { return {REG_DWORD, QByteArray(reinterpret_cast<const char *>(&n), sizeof n)}; }
Value text(const QString &s, DWORD type = REG_SZ) { return {type, QByteArray(reinterpret_cast<const char *>(s.utf16()), (s.size() + 1) * 2)}; }
QString asText(const Value &v) { return QString::fromWCharArray(reinterpret_cast<const wchar_t *>(v.data.constData()), v.data.size() / 2).section(QChar(0), 0, 0); }
DWORD asNumber(const QString &key, const QString &name, DWORD fallback)
{
    Value v;
    return readValue(key, name, &v) && v.type == REG_DWORD && v.data.size() == 4 ? *reinterpret_cast<const DWORD *>(v.data.constData()) : fallback;
}

struct Change { QString key, name; Value value; };
// Changes the values that differ, after noting what they were. False: nothing
// was changed, or nothing could be noted.
bool put(const QList<Change> &changes)
{
    QJsonObject state = readObject(stateFile()), was = state["look"].toObject();
    QList<Change> todo;
    for (const Change &c : changes) {
        Value old;
        const bool there = readValue(c.key, c.name, &old);
        if (there && old.type == c.value.type && old.data == c.value.data) continue;
        const QString at = c.key + "|" + c.name;
        if (!was.contains(at)) was[at] = there ? QJsonValue(QJsonObject{{"type", int(old.type)}, {"data", QString::fromLatin1(old.data.toBase64())}}) : QJsonValue();
        todo << c;
    }
    if (todo.isEmpty()) return false;
    state["look"] = was;
    if (!writeState(state)) { qWarning() << "can't note Windows' look, so it stays:" << stateFile(); return false; }
    for (const Change &c : std::as_const(todo)) writeValue(c.key, c.name, c.value);
    return true;
}

// ── Telling Windows ─────────────────────────────────────────────────────────
void tellColours()
{
    DWORD_PTR out = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, LPARAM(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG, 200, &out);
}
void loadPointer(int size)
{
    SystemParametersInfoW(SPI_SETCURSORSIZE, 0, reinterpret_cast<void *>(INT_PTR(size)), SPIF_UPDATEINIFILE);
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_SENDCHANGE);
}

// ── The shell's look ────────────────────────────────────────────────────────
QColor accent()
{
    const QColor c(readObject(paths::configDir() + "/colors/Colors.json")["primary"].toString());
    return c.isValid() ? c : QColor("#ff5449");
}
void colours()
{
    const bool light = readObject(paths::configDir() + "/palette.json")["mode"].toString() == "light";
    const QColor c = accent();
    const DWORD r = c.red(), g = c.green(), b = c.blue(), abgr = 0xFF000000 | b << 16 | g << 8 | r, argb = 0xC4000000 | r << 16 | g << 8 | b;
    QByteArray shades; // lightest to darkest, and a spare
    for (const auto &[k, white] : {std::pair{.4, .6}, {.6, .4}, {.8, .2}, {1., 0.}, {.8, 0.}, {.6, 0.}, {.4, 0.}, {.9, .1}}) {
        for (DWORD v : {r, g, b}) shades += char(qBound(0, qRound(v * k + 255 * white), 255));
        shades += '\0';
    }
    const DWORD start = 0xFF000000 | DWORD(qRound(b * .8)) << 16 | DWORD(qRound(g * .8)) << 8 | DWORD(qRound(r * .8));
    const bool changed = put({
        {PERSONALIZE, "AppsUseLightTheme", number(light)}, {PERSONALIZE, "SystemUsesLightTheme", number(light)},
        {PERSONALIZE, "EnableTransparency", number(1)}, {PERSONALIZE, "ColorPrevalence", number(0)},
        {DESKTOP, "AutoColorization", number(0)}, // or a slideshow behind us would keep changing the accent
        {DWM, "AccentColor", number(abgr)}, {DWM, "ColorizationColor", number(argb)}, {DWM, "ColorizationAfterglow", number(argb)},
        {ACCENT, "AccentPalette", {REG_BINARY, shades}}, {ACCENT, "AccentColorMenu", number(abgr)}, {ACCENT, "StartColorMenu", number(start)}});
    if (changed) tellColours();
}
void pointer() // made by the installer for this screen
{
    const QDir dir(QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../cursors"));
    QFile roles(dir.filePath("roles.txt")), size(dir.filePath("size.txt"));
    if (!roles.open(QIODevice::ReadOnly) || !size.open(QIODevice::ReadOnly)) return;
    const int base = size.readAll().trimmed().toInt();
    QList<Change> all{{CURSORS, "", text("Astral-Comet")}, {CURSORS, "Scheme Source", number(0)}, {CURSORS, "CursorBaseSize", number(DWORD(base))}};
    for (const QByteArray &line : roles.readAll().split('\n')) {
        const QList<QByteArray> p = line.trimmed().split('\t');
        if (p.size() == 2) all << Change{CURSORS, QString::fromUtf8(p[0]), text(QDir::toNativeSeparators(dir.filePath(QString::fromUtf8(p[1]))), REG_EXPAND_SZ)};
    }
    if (base > 0 && put(all)) loadPointer(base);
}
// Behind the shell's own wallpaper: seen for a moment after signing in. A
// slideshow or Spotlight can't be put back once it is replaced: left alone.
void background()
{
    if (asNumber("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Wallpapers", "BackgroundType", 0) >= 2) return;
    QFile f(paths::cacheDir() + "/current_wallpaper.link");
    if (!f.open(QIODevice::ReadOnly)) return;
    const QString picture = QDir::toNativeSeparators(paths::toNative(QString::fromUtf8(f.readAll()).trimmed()));
    if (!QFileInfo(picture).isFile()) return;
    if (put({{DESKTOP, "WallPaper", text(picture)}, {DESKTOP, "WallpaperStyle", text("10")}, {DESKTOP, "TileWallpaper", text("0")}}))
        SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, const_cast<wchar_t *>(w(picture)), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
}
void restoreLook(const QJsonObject &was)
{
    bool cursors = false, picture = false;
    for (auto it = was.begin(); it != was.end(); ++it) {
        const QString key = it.key().section('|', 0, 0), name = it.key().section('|', 1);
        const QJsonObject o = it->toObject();
        if (it->isNull()) RegDeleteKeyValueW(HKEY_CURRENT_USER, w(key), w(name));
        else writeValue(key, name, {DWORD(o["type"].toInt()), QByteArray::fromBase64(o["data"].toString().toLatin1())});
        cursors |= key == CURSORS;
        picture |= name == "WallPaper";
    }
    if (cursors) {
        loadPointer(int(asNumber(CURSORS, "CursorBaseSize", 32)));
        if (was[CURSORS + "|CursorBaseSize"].isNull()) RegDeleteKeyValueW(HKEY_CURRENT_USER, w(CURSORS), L"CursorBaseSize"); // the call above wrote it
    }
    if (picture) {
        Value v;
        QString old = readValue(DESKTOP, "WallPaper", &v) ? asText(v) : QString();
        SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, const_cast<wchar_t *>(w(old)), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    }
    tellColours();
}

// ── Windows' own interface ──────────────────────────────────────────────────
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
void hideBars() { for (HWND h : explorerBars()) if (IsWindowVisible(h)) ShowWindow(h, SW_HIDE); }
UINT_PTR barState(int set = -1) // auto-hide, or it would keep its strip of the screen
{
    APPBARDATA d{};
    d.cbSize = sizeof d;
    d.hWnd = explorerBars().value(0);
    if (!d.hWnd) return 0;
    if (set < 0) return SHAppBarMessage(ABM_GETSTATE, &d);
    d.lParam = set;
    return SHAppBarMessage(ABM_SETSTATE, &d);
}
// Focus assist on "priority only" keeps Windows' banners away; the setting has
// no public API, only the state name the Settings app itself writes.
int quiet(int set = -1)
{
    struct Name { ULONG d[2]; } name = {{0xA3BF1C75, 0x0D83063E}};
    using Update = LONG(NTAPI *)(const Name *, const void *, ULONG, const GUID *, const void *, ULONG, ULONG);
    using Query = LONG(NTAPI *)(const Name *, const GUID *, const void *, ULONG *, void *, ULONG *);
    const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    const auto update = reinterpret_cast<Update>(reinterpret_cast<void *>(GetProcAddress(nt, "NtUpdateWnfStateData")));
    const auto query = reinterpret_cast<Query>(reinterpret_cast<void *>(GetProcAddress(nt, "NtQueryWnfStateData")));
    if (!update || !query) return 0;
    ULONG value = 0, size = sizeof value, stamp = 0;
    if (set < 0) return query(&name, nullptr, nullptr, &stamp, &value, &size) == 0 ? int(value) : 0;
    value = ULONG(set);
    update(&name, &value, sizeof value, nullptr, nullptr, 0, 0);
    return set;
}
int minimizeAnimation(int set = -1)
{
    ANIMATIONINFO a{sizeof a, set};
    SystemParametersInfoW(set < 0 ? SPI_GETANIMATION : SPI_SETANIMATION, sizeof a, &a, 0);
    return a.iMinAnimate;
}
// Only the program that had the last input may change this one: if Windows
// refuses, a harmless key-up of our own makes that us (as in forceForeground).
void foregroundLock(DWORD ms)
{
    for (int i = 0; i < 5; ++i) {
        DWORD now = ~ms;
        SystemParametersInfoW(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, reinterpret_cast<void *>(UINT_PTR(ms)), 0);
        if (SystemParametersInfoW(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &now, 0) && now == ms) return;
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = 0xE8; // unassigned
        in.ki.dwFlags = KEYEVENTF_KEYUP;
        in.ki.dwExtraInfo = 0x41535452;
        SendInput(1, &in, sizeof in);
        Sleep(20);
    }
    qWarning() << "Windows kept its foreground lock";
}
void CALLBACK shown(HWINEVENTHOOK, DWORD, HWND h, LONG object, LONG child, DWORD, DWORD)
{
    if (object != OBJID_WINDOW || child != CHILDID_SELF || !h) return;
    wchar_t cls[64] = L"";
    GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd")) hideBars();
}
void restoreInterface(const QJsonObject &was)
{
    // None of these is written to the profile: they'd end with the session.
    minimizeAnimation(was["minimize"].toInt(1));
    SystemParametersInfoW(SPI_SETWINARRANGING, was["snap"].toInt(1), nullptr, 0);
    foregroundLock(DWORD(was["foreground"].toInteger(200000)));
    quiet(was["quiet"].toInt());
    if (was.contains("taskbar")) {
        barState(was["taskbar"].toInt());
        for (HWND h : explorerBars()) ShowWindow(h, SW_SHOWNA);
    }
}
// Explorer brings its bar back now and then (new colours, a restart, a new
// monitor). On a thread of its own, so it is gone again before it is seen even
// while the shell is busy loading.
std::thread s_keeper;
std::atomic<DWORD> s_keeperId{0};
void keepHidden()
{
    const HWINEVENTHOOK hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, shown, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    SetTimer(nullptr, 0, 1000, nullptr);
    hideBars();
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { if (m.message == WM_TIMER) hideBars(); DispatchMessageW(&m); }
    UnhookWinEvent(hook);
}
// Windows tells every program about a new look and waits for each: never on
// the shell's own thread.
std::mutex s_look;
std::atomic<bool> s_over{false};
void apply(bool gestures, bool theme, bool first)
{
    std::thread([=] {
        const std::lock_guard l(s_look);
        if (s_over) return;
        if (gestures) { // three fingers change the workspace; four would open the task view
            QList<Change> off;
            for (const char *n : {"ThreeFingerSlideEnabled", "ThreeFingerTapEnabled", "FourFingerSlideEnabled", "FourFingerTapEnabled"})
                off << Change{"Software\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad", n, number(0)};
            put(off);
        }
        if (!theme) return;
        colours();
        if (first) pointer();
        background();
    }).detach();
}
}

namespace platform {
bool windowsUiHidden()
{
    static const bool on = !qEnvironmentVariableIsSet("ASTRAL_KEEP_TASKBAR") && readObject(paths::home() + "/.config/astral/astral.json")["hideWindowsUi"].toBool(true);
    return on;
}
void takeWindows()
{
    const bool theme = !qEnvironmentVariableIsSet("ASTRAL_KEEP_LOOK") && readObject(paths::home() + "/.config/astral/astral.json")["windowsTheme"].toBool(true);
    // A crash may have left the note behind; then that is what Windows had.
    QJsonObject state = readObject(stateFile()), was = state["interface"].toObject();
    if (was.isEmpty()) {
        DWORD foreground = 0;
        BOOL snap = TRUE;
        SystemParametersInfoW(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &foreground, 0);
        SystemParametersInfoW(SPI_GETWINARRANGING, 0, &snap, 0);
        was = {{"minimize", minimizeAnimation()}, {"snap", int(snap)}, {"foreground", qint64(foreground)}, {"quiet", quiet()}};
    }
    if (windowsUiHidden() && !was.contains("taskbar")) was["taskbar"] = int(barState());
    state["interface"] = was;
    if (!writeState(state)) qWarning() << "can't write" << stateFile();
    minimizeAnimation(0);
    foregroundLock(0);
    quiet(1);
    if (windowsUiHidden()) {
        SystemParametersInfoW(SPI_SETWINARRANGING, FALSE, nullptr, 0); // snapping, shaking, the layouts at the top edge
        barState(ABS_AUTOHIDE);
        s_keeper = std::thread([] { s_keeperId = GetCurrentThreadId(); keepHidden(); });
    }
    apply(windowsUiHidden(), theme, true);
    if (!theme) return;
    // A new wallpaper recolours Windows as well.
    auto *watch = new QFileSystemWatcher(qApp);
    auto *settle = new QTimer(qApp);
    settle->setSingleShot(true);
    settle->setInterval(400);
    const auto look = [watch] {
        // (a file that is replaced drops out of the watcher)
        for (const QString &f : {paths::configDir() + "/colors/Colors.json", paths::configDir() + "/palette.json", paths::cacheDir() + "/current_wallpaper.link"})
            if (!watch->files().contains(f) && QFile::exists(f)) watch->addPath(f);
    };
    look();
    QObject::connect(watch, &QFileSystemWatcher::fileChanged, settle, qOverload<>(&QTimer::start));
    QObject::connect(settle, &QTimer::timeout, qApp, [look] { look(); apply(false, true, false); });
}
void giveWindowsBack(bool look)
{
    s_over = true;
    if (s_keeper.joinable()) { // (again and again: it may not have its queue yet)
        while (WaitForSingleObject(s_keeper.native_handle(), 20) == WAIT_TIMEOUT) if (s_keeperId) PostThreadMessageW(s_keeperId, WM_QUIT, 0, 0);
        s_keeper.join();
    }
    const std::lock_guard l(s_look);
    QJsonObject state = readObject(stateFile());
    if (state.contains("interface")) restoreInterface(state["interface"].toObject());
    state.remove("interface");
    if (look) {
        if (state.contains("look")) restoreLook(state["look"].toObject());
        state.remove("look");
    }
    writeState(state);
}
}
