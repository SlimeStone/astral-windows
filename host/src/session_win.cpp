// Locking, signing out, shutting down, and getting Windows back in one piece
// if the shell should die.
#include "win.h"
#include "platform.h"
#include "paths.h"
#include <lm.h>
#include <powrprof.h>
#include <wtsapi32.h>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QGuiApplication>
#include <QTimer>
#include <QWindow>
#include <atomic>
#include <thread>

static std::wstring selfPath()
{
    wchar_t b[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, b, MAX_PATH * 2);
    return b;
}
static void setPolicy(const wchar_t *name, bool on)
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    const DWORD one = 1;
    if (on) RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE *>(&one), sizeof one);
    else RegDeleteValueW(k, name);
    RegCloseKey(k);
}
void allowWinL(bool allow) { setPolicy(L"DisableLockWorkstation", !allow); }

// Gives every window back what the shell changed about it.
void restoreWindows()
{
    EnumWindows([](HWND h, LPARAM) -> BOOL {
        if (const HANDLE s = GetPropW(h, PROP_STYLE)) {
            SetWindowLongPtrW(h, GWL_STYLE, GetWindowLongPtrW(h, GWL_STYLE) | (LONG_PTR(s) & (WS_CAPTION | WS_THICKFRAME)));
            RemovePropW(h, PROP_STYLE);
            SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
        }
        if (GetPropW(h, PROP_PARKED)) {
            RemovePropW(h, PROP_PARKED);
            SetWindowRgn(h, nullptr, TRUE);
            if (GetPropW(h, PROP_GLASS)) { SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA); RemovePropW(h, PROP_GLASS); }
            RECT r;
            const int below = GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN);
            if (GetWindowRect(h, &r) && r.top >= below)
                SetWindowPos(h, nullptr, 60, 60, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
        return TRUE;
    }, 0);
}

namespace platform {
void watchSession(HWND h) { WTSRegisterSessionNotification(h, NOTIFY_FOR_THIS_SESSION); }

// ── The guard: a second, tiny process that outlives this one ────────────────
static HANDLE cleanEvent(DWORD pid)
{
    return CreateEventW(nullptr, TRUE, FALSE, (L"Local\\AstralClean-" + std::to_wstring(pid)).c_str());
}
static HANDLE s_clean = nullptr;
static void spawnGuard(const wchar_t *role)
{
    if (!s_clean) s_clean = cleanEvent(GetCurrentProcessId());
    if (qEnvironmentVariableIsSet("ASTRAL_NO_GUARD")) return;
    std::wstring cmd = L"\"" + selfPath() + L"\" --watchdog " + std::to_wstring(GetCurrentProcessId());
    SetEnvironmentVariableW(L"ASTRAL_GUARD", role);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &si, &pi)
        || CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    SetEnvironmentVariableW(L"ASTRAL_GUARD", nullptr);
}
bool startsWithWindows()
{
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Astral", RRF_RT_ANY, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}
void startGuard() { spawnGuard(L"shell"); }
void markClean() { if (s_clean) SetEvent(s_clean); }

int watchdog(unsigned pid)
{
    wchar_t role[16] = L"shell";
    GetEnvironmentVariableW(L"ASTRAL_GUARD", role, 16);
    const bool lock = !wcscmp(role, L"lock");
    const HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid), clean = cleanEvent(pid);
    if (p) WaitForSingleObject(p, INFINITE);
    const bool meant = WaitForSingleObject(clean, 0) == WAIT_OBJECT_0;
    if (lock) {
        setPolicy(L"DisableTaskMgr", false);
        if (!meant) { // the lock screen died: Windows' own takes over
            allowWinL(true);
            LockWorkStation();
        }
        return 0;
    }
    if (meant) return 0;
    allowWinL(true);
    restoreWindows();
    giveWindowsBack(false); // the taskbar at once; the colours only if we give up
    // Start it again, but not for ever.
    HKEY k = nullptr;
    DWORD state[2] = {0, 0}, size = sizeof state;
    const DWORD now = DWORD(GetTickCount64() / 1000);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Astral", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) != ERROR_SUCCESS) { giveWindowsBack(true); return 0; }
    RegQueryValueExW(k, L"Crashes", nullptr, nullptr, reinterpret_cast<BYTE *>(state), &size);
    if (now - state[0] > 120) { state[0] = now; state[1] = 0; }
    ++state[1];
    RegSetValueExW(k, L"Crashes", 0, REG_BINARY, reinterpret_cast<const BYTE *>(state), sizeof state);
    RegCloseKey(k);
    if (state[1] > 3) { giveWindowsBack(true); return 0; }
    std::wstring cmd = L"\"" + selfPath() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) giveWindowsBack(true);
    return 0;
}

int restoreEverything()
{
    if (const HWND h = FindWindowW(L"AstralMessages", nullptr)) { qWarning() << "the shell is running" << h; return 1; }
    allowWinL(true);
    restoreWindows();
    giveWindowsBack(true);
    return 0;
}

bool freshLogin()
{
    if (qEnvironmentVariableIsSet("ASTRAL_FRESH")) return true;
    HKEY k = nullptr;
    DWORD how = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Volatile Environment\\Astral", 0, nullptr, REG_OPTION_VOLATILE, KEY_READ, nullptr, &k, &how) != ERROR_SUCCESS) return false;
    RegCloseKey(k);
    return how == REG_CREATED_NEW_KEY;
}

// ── The lock ────────────────────────────────────────────────────────────────
static HWND s_guard = nullptr;
static HHOOK s_hook = nullptr;
static std::thread s_hookThread;
static DWORD s_hookId = 0;

static void windowsLock()
{
    allowWinL(true);
    LockWorkStation();
    QMetaObject::invokeMethod(qApp, [] { QTimer::singleShot(3000, [] { if (FindWindowW(L"AstralMessages", nullptr)) allowWinL(false); }); });
}
static LRESULT CALLBACK lockKeys(int code, WPARAM w, LPARAM l)
{
    if (code == HC_ACTION) {
        const auto *k = reinterpret_cast<const KBDLLHOOKSTRUCT *>(l);
        const bool alt = k->flags & LLKHF_ALTDOWN, ctrl = GetAsyncKeyState(VK_CONTROL) & 0x8000, down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
        if (k->vkCode == VK_F12) { if (down) windowsLock(); return 1; } // Windows Hello, a PIN…
        if (k->vkCode == VK_LWIN || k->vkCode == VK_RWIN || k->vkCode == VK_APPS) return 1;
        if (alt && (k->vkCode == VK_TAB || k->vkCode == VK_ESCAPE || k->vkCode == VK_F4 || k->vkCode == VK_SPACE)) return 1;
        if (ctrl && k->vkCode == VK_ESCAPE) return 1;
    }
    return CallNextHookEx(nullptr, code, w, l);
}
void engageLockGuard(bool on)
{
    if (on == (s_guard != nullptr)) return;
    static QTimer *front = nullptr;
    if (on) {
        makeMessageWindow(); // hears about the Windows session being unlocked
        WNDCLASSW c{};
        c.lpfnWndProc = DefWindowProcW;
        c.hInstance = GetModuleHandleW(nullptr);
        c.lpszClassName = L"AstralLockGuard";
        RegisterClassW(&c);
        s_guard = CreateWindowExW(WS_EX_TOOLWINDOW, c.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, c.hInstance, nullptr);
        spawnGuard(L"lock");
        setPolicy(L"DisableTaskMgr", true);
        s_hookThread = std::thread([] {
            s_hookId = GetCurrentThreadId();
            s_hook = SetWindowsHookExW(WH_KEYBOARD_LL, lockKeys, GetModuleHandleW(nullptr), 0);
            MSG m;
            while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
            UnhookWindowsHookEx(s_hook);
        });
        // Nothing gets in front of it, or takes the keyboard.
        front = new QTimer(qApp);
        QObject::connect(front, &QTimer::timeout, [] {
            const auto all = QGuiApplication::topLevelWindows();
            HWND main = nullptr;
            for (QWindow *w : all)
                if (w->isVisible()) { raiseLock(w); if (!main) main = HWND(w->winId()); }
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (main && pid != GetCurrentProcessId()) forceForeground(main);
        });
        front->start(120);
    } else {
        delete front;
        front = nullptr;
        PostThreadMessageW(s_hookId, WM_QUIT, 0, 0);
        if (s_hookThread.joinable()) s_hookThread.join();
        setPolicy(L"DisableTaskMgr", false);
        DestroyWindow(s_guard);
        s_guard = nullptr;
        markClean();
    }
}

bool verifyPassword(const QString &password, QString *error)
{
    wchar_t user[UNLEN + 1]; DWORD n = UNLEN + 1;
    GetUserNameW(user, &n);
    QList<QPair<QString, QString>> tries = {{QString::fromWCharArray(user), "."}};
    const QString domain = qEnvironmentVariable("USERDOMAIN"), pc = qEnvironmentVariable("COMPUTERNAME");
    if (!domain.isEmpty() && domain.compare(pc, Qt::CaseInsensitive)) tries.prepend({QString::fromWCharArray(user), domain});
    // A Microsoft account signs in under its address.
    BYTE *info = nullptr;
    if (NetUserGetInfo(nullptr, user, 24, &info) == NERR_Success && info) {
        const auto *u = reinterpret_cast<const USER_INFO_24 *>(info);
        if (u->usri24_internet_identity && u->usri24_internet_principal_name) tries << qMakePair(QString::fromWCharArray(u->usri24_internet_principal_name), QString("MicrosoftAccount"));
    }
    if (info) NetApiBufferFree(info);
    std::wstring pw = password.toStdWString();
    bool ok = false;
    DWORD last = 0;
    for (const auto &[u, d] : std::as_const(tries)) {
        HANDLE token = nullptr;
        if (LogonUserW(LPCWSTR(u.utf16()), LPCWSTR(d.utf16()), pw.c_str(), LOGON32_LOGON_INTERACTIVE, LOGON32_PROVIDER_DEFAULT, &token)) { CloseHandle(token); ok = true; break; }
        last = GetLastError();
        // These come only after the password was right.
        if (last == ERROR_PASSWORD_EXPIRED || last == ERROR_PASSWORD_MUST_CHANGE || last == ERROR_LOGON_TYPE_NOT_GRANTED || last == ERROR_INVALID_LOGON_HOURS) { ok = true; break; }
        if (last == ERROR_ACCOUNT_RESTRICTION && password.isEmpty()) { ok = true; break; }
    }
    SecureZeroMemory(pw.data(), pw.size() * sizeof(wchar_t));
    if (!ok && error) {
        if (last == ERROR_ACCOUNT_LOCKED_OUT) *error = "The account is locked for a while";
        else {
            static int misses = 0;
            if (++misses % 2 == 0) *error = "PIN or fingerprint? F12 opens Windows' own lock";
        }
    }
    return ok;
}

// ── Leaving ─────────────────────────────────────────────────────────────────
static void privilege()
{
    HANDLE t = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &t)) return;
    TOKEN_PRIVILEGES p{};
    p.PrivilegeCount = 1;
    p.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &p.Privileges[0].Luid);
    AdjustTokenPrivileges(t, FALSE, &p, 0, nullptr, nullptr);
    CloseHandle(t);
}
void leaveSession(const QString &how)
{
    privilege();
    const DWORD why = SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_MINOR_OTHER | SHTDN_REASON_FLAG_PLANNED;
    if (qEnvironmentVariableIsSet("ASTRAL_DRY_RUN")) { qInfo() << "would leave:" << how; return; }
    // A full shutdown, not Windows' hybrid one: that would leave the disk
    // half-open for the other system on it.
    if (how == "shutdown") ExitWindowsEx(EWX_POWEROFF, why);
    else if (how == "reboot") ExitWindowsEx(EWX_REBOOT, why);
    else if (how == "logoff") ExitWindowsEx(EWX_LOGOFF, why);
    else if (how == "hibernate") SetSuspendState(TRUE, FALSE, FALSE);
    else if (how == "lock") windowsLock();
    else if (how == "suspend") {
        SYSTEM_POWER_CAPABILITIES c{};
        CallNtPowerInformation(SystemPowerCapabilities, nullptr, 0, &c, sizeof c);
        if (reinterpret_cast<const BYTE *>(&c)[20]) /* AoAc */ PostMessageW(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2); // modern standby follows the screen
        else SetSuspendState(FALSE, FALSE, FALSE);
    }
}
}
