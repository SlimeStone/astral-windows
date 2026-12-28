"""Puts the Astral desktop on Windows, and takes it off again.

setup.py install REPO [--scale 1.6] [--no-admin] [--no-vscode] [--no-explorer] [--reset] [--no-start]
setup.py uninstall

Everything that is changed is written down first (%LOCALAPPDATA%\\Astral\\backup),
and uninstall puts it back. Only the part marked "administrator" needs rights;
Windows asks, and saying no leaves just that part out.
"""
import argparse
import base64
import ctypes
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
import winreg
from ctypes import wintypes
from pathlib import Path

HOME = Path(os.environ["USERPROFILE"])
ROOT = Path(os.environ["LOCALAPPDATA"]) / "Astral"
APP, BACKUP = ROOT / "app", ROOT / "backup"
SHARED = Path(os.environ.get("ProgramData", "C:/ProgramData")) / "Astral"  # for what Windows itself reads
UNIX_HOME = "/" + HOME.as_posix()  # how the shell writes the home folder
QUIET = 0x08000000  # CREATE_NO_WINDOW
HIVES = {"HKCU": winreg.HKEY_CURRENT_USER, "HKLM": winreg.HKEY_LOCAL_MACHINE, "HKU": winreg.HKEY_USERS}
user32, shell32 = ctypes.WinDLL("user32"), ctypes.WinDLL("shell32")


def say(*a):
    print("  ", *a, flush=True)


def tool(*args, wait=True):
    cmd = [str(APP / "bin/astral-tool.exe"), *map(str, args)]
    return subprocess.run(cmd, creationflags=QUIET, timeout=30, check=False).returncode if wait else subprocess.Popen(cmd, creationflags=QUIET)


def quiet(*cmd):
    """A Windows program that may be missing, or fail: neither matters."""
    try:
        subprocess.run(cmd, capture_output=True, creationflags=QUIET, timeout=60, check=False)
    except (OSError, subprocess.TimeoutExpired):
        pass


# ── The registry, with a memory ─────────────────────────────────────────────
class Registry:
    """Writes down what a value was before the first change to it."""

    def __init__(self, file):
        self.file = file
        self.was = json.loads(file.read_text(encoding="utf-8")) if file.exists() else {}

    @staticmethod
    def read(hive, key, name):
        try:
            with winreg.OpenKey(HIVES[hive], key, 0, winreg.KEY_READ | winreg.KEY_WOW64_64KEY) as k:
                return winreg.QueryValueEx(k, name)
        except OSError:
            return None

    def put(self, hive, key, name, value, kind=None):
        kind = kind or (winreg.REG_DWORD if isinstance(value, int) else winreg.REG_BINARY if isinstance(value, bytes) else winreg.REG_SZ)
        at = "|".join((hive, key, name))
        if at not in self.was:
            old = self.read(hive, key, name)
            self.was[at] = None if old is None else [old[1], base64.b64encode(old[0]).decode() if isinstance(old[0], bytes) else old[0], isinstance(old[0], bytes)]
            self.file.parent.mkdir(parents=True, exist_ok=True)
            self.file.write_text(json.dumps(self.was, indent=1), encoding="utf-8")
        with winreg.CreateKeyEx(HIVES[hive], key, 0, winreg.KEY_SET_VALUE | winreg.KEY_WOW64_64KEY) as k:
            winreg.SetValueEx(k, name, 0, kind, value)

    def restore(self):
        for at, old in reversed(self.was.items()):
            hive, key, name = at.split("|")
            try:
                if old is None:
                    with winreg.OpenKey(HIVES[hive], key, 0, winreg.KEY_SET_VALUE | winreg.KEY_WOW64_64KEY) as k:
                        winreg.DeleteValue(k, name)
                    self.prune(hive, key)
                else:
                    kind, value, raw = old
                    with winreg.CreateKeyEx(HIVES[hive], key, 0, winreg.KEY_SET_VALUE | winreg.KEY_WOW64_64KEY) as k:
                        winreg.SetValueEx(k, name, 0, kind, base64.b64decode(value) if raw else value)
            except FileNotFoundError:
                pass
            except OSError as e:
                say("couldn't restore", at, "-", e)
        if self.file.exists():
            self.file.unlink()
        self.was = {}

    @staticmethod
    def prune(hive, key):
        """Drops the key if we left it empty, and only keys we may have made."""
        while key.count("\\") > 1 and any(t in key for t in ("CLSID\\", "Astral", "Serialize", "DriveIcons", "PersonalizationCSP", "Shell Icons")):
            try:
                with winreg.OpenKey(HIVES[hive], key, 0, winreg.KEY_READ | winreg.KEY_WOW64_64KEY) as k:
                    subs, values, _ = winreg.QueryInfoKey(k)
                if subs or values:
                    return
                winreg.DeleteKeyEx(HIVES[hive], key, winreg.KEY_WOW64_64KEY)
            except OSError:
                return
            key = key.rpartition("\\")[0]


# ── Files ───────────────────────────────────────────────────────────────────
def digest(data):
    return hashlib.sha1(data, usedforsecurity=False).hexdigest()


def content(src, rel):
    data = src.read_bytes()
    if rel == ".cache/quickshell/settings.json":  # "~" is the shell's home
        data = data.replace(b'"~/', b'"' + UNIX_HOME.encode() + b"/")
    if rel == ".config/matugen/templates/windows-terminal.json":
        data = data.replace(b'"size": 10.5', b'"size": %s' % terminal_size())
    return data


def terminal_size():
    """10.5 pt at the desktop's scale, in points at Windows' own."""
    return f"{round(10.5 * SCALE * 96 / windows_dpi() * 2) / 2:g}".encode()


def windows_dpi():
    return user32.GetDpiForSystem() if hasattr(user32, "GetDpiForSystem") else 96


def screen():
    return user32.GetSystemMetrics(0), user32.GetSystemMetrics(1)


def scale(wanted):
    if wanted:
        return wanted
    w, h = screen()  # as the shell works it out: the Linux desktop is 1600 x 1000 at 1.6
    return min(4, max(.75, round(min(w / 1600, h / 900) * 20) / 20))


def copy_home(src, reset):
    """The desktop's files into the profile. What was there is backed up; what
    has been changed since the last install (settings, say) is kept."""
    listed = BACKUP / "files.json"
    ours = json.loads(listed.read_text(encoding="utf-8")) if listed.exists() else {}
    now, kept, saved = {}, 0, 0
    for f in sorted(p for p in src.rglob("*") if p.is_file()):
        rel = f.relative_to(src).as_posix()
        to, data = HOME / rel, content(f, rel)
        new = digest(data)
        now[rel] = new
        if to.exists():
            have = digest(to.read_bytes())
            if have == new:
                continue
            if rel in ours:
                if have != ours[rel] and not reset:
                    now[rel] = ours[rel]
                    kept += 1
                    continue
            else:
                old = BACKUP / "files" / rel
                old.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(to, old)
                saved += 1
        to.parent.mkdir(parents=True, exist_ok=True)
        to.write_bytes(data)
    for rel in ours.keys() - now.keys():  # gone from this version
        old = HOME / rel
        if old.exists() and digest(old.read_bytes()) == ours[rel]:
            old.unlink()
    listed.parent.mkdir(parents=True, exist_ok=True)
    listed.write_text(json.dumps(now), encoding="utf-8")
    say(f"{len(now)} files" + (f", {saved} of yours backed up" if saved else "") + (f", {kept} changed since and kept" if kept else ""))


def wallpaper_links():
    cache = HOME / ".cache"
    picture = HOME / "Pictures/wallpapers" / (cache / "current_wallpaper.name").read_text(encoding="utf-8").strip()
    for n in ("current_wallpaper", "current_wallpaper_source"):
        if not (cache / (n + ".link")).exists():
            shutil.copyfile(picture, cache / n)
            (cache / (n + ".link")).write_text(picture.as_posix() + "\n", encoding="utf-8", newline="\n")
    now = Path((cache / "current_wallpaper.link").read_text(encoding="utf-8").strip())
    return now if now.exists() else picture


# ── The parts ───────────────────────────────────────────────────────────────
def stop(_=None):
    if (APP / "bin/astral-tool.exe").exists():
        tool("qs", "kill")
        time.sleep(1.5)
    # Whatever still runs out of our folder would keep it from being replaced.
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    k.OpenProcess.restype = ctypes.c_void_p
    pids, got = (ctypes.c_uint32 * 8192)(), ctypes.c_uint32()
    k.K32EnumProcesses(pids, ctypes.sizeof(pids), ctypes.byref(got))
    mine = str(APP).lower() + "\\"
    for pid in pids[:got.value // 4]:
        h = k.OpenProcess(0x1001, False, pid)  # terminate, and ask its name
        if not h:
            continue
        name, n = ctypes.create_unicode_buffer(32768), ctypes.c_uint32(32768)
        if pid != os.getpid() and k.QueryFullProcessImageNameW(ctypes.c_void_p(h), 0, name, ctypes.byref(n)) and name.value.lower().startswith(mine):
            k.TerminateProcess(ctypes.c_void_p(h), 0)
            k.WaitForSingleObject(ctypes.c_void_p(h), 2000)
        k.CloseHandle(ctypes.c_void_p(h))


def link_tools():
    links = [(APP / "bin/astral-tool.exe", APP / "bin" / (n + ".exe")) for n in (APP / "bin/names.txt").read_text().split()]
    for main, to in [*links, (APP / "astral.exe", APP / "files.exe")]:  # one program, many names
        if to.exists():
            to.unlink()
        try:
            os.link(main, to)
        except OSError:  # not NTFS
            shutil.copyfile(main, to)


FONTS = {"JetBrainsMonoNerdFont-Regular": "JetBrainsMono NF Regular", "JetBrainsMonoNerdFont-Bold": "JetBrainsMono NF Bold", "JetBrainsMonoNerdFont-Italic": "JetBrainsMono NF Italic",
         "JetBrainsMonoNerdFont-BoldItalic": "JetBrainsMono NF Bold Italic", "AdwaitaSans-Regular": "Adwaita Sans Regular", "AdwaitaSans-Italic": "Adwaita Sans Italic", "AdwaitaSans-Medium": "Adwaita Sans Medium", "AdwaitaSans-SemiBold": "Adwaita Sans SemiBold",
         "AdwaitaSans-Bold": "Adwaita Sans Bold", "AdwaitaSans-BoldItalic": "Adwaita Sans Bold Italic", "Orbitron-Regular": "Orbitron Regular", "Orbitron-SemiBold": "Orbitron SemiBold", "Orbitron-Bold": "Orbitron Bold"}


def fonts(reg):
    """For the terminal, VS Code and other programs; the shell loads its own."""
    dst = Path(os.environ["LOCALAPPDATA"]) / "Microsoft/Windows/Fonts"
    dst.mkdir(parents=True, exist_ok=True)
    n = 0
    for f in sorted((HOME / ".local/share/fonts").glob("*.ttf")):
        name = FONTS.get(f.stem)
        if not name:
            continue
        to = dst / ("Astral-" + f.name)
        if not to.exists():
            shutil.copyfile(f, to)
        reg.put("HKCU", r"Software\Microsoft\Windows NT\CurrentVersion\Fonts", name + " (TrueType)", str(to))
        ctypes.WinDLL("gdi32").AddFontResourceW(str(to))
        n += 1
    user32.PostMessageW(0xFFFF, 0x001D, 0, 0)  # WM_FONTCHANGE
    say(n, "fonts for other programs")


def cursors(reg, repo):
    out = ROOT / "cursors"
    r = subprocess.run([sys.executable, str(APP / "cursors.py"), str(repo / "system/cursors"), str(out), str(windows_dpi() / 96), str(SCALE)], capture_output=True, text=True, creationflags=QUIET, check=False)
    if r.returncode:
        say("the pointer couldn't be made:", r.stderr[-300:])
        return
    base, key = int(r.stdout), r"Control Panel\Cursors"
    for line in (out / "roles.txt").read_text().splitlines():
        role, f = line.split("\t")
        reg.put("HKCU", key, role, str(out / f), winreg.REG_EXPAND_SZ)
    reg.put("HKCU", key, "", "Astral-Comet")
    reg.put("HKCU", key, "Scheme Source", 0)
    reg.put("HKCU", key, "CursorBaseSize", base)
    apply_cursors(base)
    say("the comet pointer,", base * windows_dpi() // 96, "px")


def apply_cursors(base):
    user32.SystemParametersInfoW(0x2029, 0, ctypes.c_void_p(base), 1)  # the size slider's own call
    user32.SystemParametersInfoW(0x0057, 0, None, 3)  # SPI_SETCURSORS


def colours(reg):
    dark = r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize"
    for name, v in (("AppsUseLightTheme", 0), ("SystemUsesLightTheme", 0), ("EnableTransparency", 1), ("ColorPrevalence", 0)):
        reg.put("HKCU", dark, name, v)
    c = json.loads((HOME / ".config/quickshell/colors/Colors.json").read_text(encoding="utf-8"))
    accent = find_accent(c)
    r, g, b = (int(accent[i:i + 2], 16) for i in (1, 3, 5))
    abgr = 0xFF000000 | b << 16 | g << 8 | r
    reg.put("HKCU", r"Software\Microsoft\Windows\DWM", "AccentColor", abgr)
    reg.put("HKCU", r"Software\Microsoft\Windows\DWM", "ColorizationColor", 0xC4000000 | r << 16 | g << 8 | b)
    reg.put("HKCU", r"Software\Microsoft\Windows\DWM", "ColorizationAfterglow", 0xC4000000 | r << 16 | g << 8 | b)
    menu = r"Software\Microsoft\Windows\CurrentVersion\Explorer\Accent"
    shades = b"".join(bytes(max(0, min(255, round(v * k + 255 * w))) for v in (r, g, b)) + b"\0" for k, w in ((.4, .6), (.6, .4), (.8, .2), (1, 0), (.8, 0), (.6, 0), (.4, 0), (.9, .1)))
    reg.put("HKCU", menu, "AccentPalette", shades)
    reg.put("HKCU", menu, "AccentColorMenu", abgr)
    reg.put("HKCU", menu, "StartColorMenu", 0xFF000000 | round(b * .8) << 16 | round(g * .8) << 8 | round(r * .8))
    out = ctypes.c_size_t()
    user32.SendMessageTimeoutW(0xFFFF, 0x001A, 0, ctypes.c_wchar_p("ImmersiveColorSet"), 2, 500, ctypes.byref(out))
    say("dark mode, accent", accent)


def find_accent(c):
    for path in (("primary",), ("colors", "primary"), ("colors", "dark", "primary")):
        v = c
        for p in path:
            v = v.get(p) if isinstance(v, dict) else None
        if isinstance(v, str) and v.startswith("#") and len(v) >= 7:
            return v[:7]
    return "#ff5449"


def background(reg, picture):
    """Behind the shell's own wallpaper: seen while it starts, and after Super+M."""
    for name, v in (("WallPaper", str(picture)), ("WallpaperStyle", "10"), ("TileWallpaper", "0")):
        reg.put("HKCU", r"Control Panel\Desktop", name, v)
    user32.SystemParametersInfoW(0x0014, 0, str(picture), 3)


KNOWN = {"Desktop": "desktop", "Documents": "documents", "Downloads": "downloads", "Music": "music", "Pictures": "pictures", "Videos": "videos"}


def known_folder(name):
    ids = {"Desktop": "Desktop", "Documents": "Personal", "Downloads": "{374DE290-123F-4565-9164-39C4925E467B}", "Music": "My Music", "Pictures": "My Pictures", "Videos": "My Video"}
    v = Registry.read("HKCU", r"Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders", ids[name])
    return Path(os.path.expandvars(v[0])) if v else HOME / name


def explorer_icons(reg, repo):
    icons = ROOT / "icons"
    clsid = r"Software\Classes\CLSID\%s\DefaultIcon"
    reg.put("HKCU", clsid % "{20D04FE0-3AEA-1069-A2D8-08002B30309D}", "", str(icons / "computer.ico"))
    reg.put("HKCU", clsid % "{f874310e-b6b7-47dc-bc84-b9e6b38f5903}", "", str(icons / "home.ico"))
    reg.put("HKCU", clsid % "{F02C1A0D-BE21-4350-88B0-7367FC96EF3C}", "", str(icons / "network.ico"))
    bin_ = r"Software\Microsoft\Windows\CurrentVersion\Explorer\CLSID\{645FF040-5081-101B-9F08-00AA002F954E}\DefaultIcon"
    for name, f in (("", "trash.ico"), ("empty", "trash.ico"), ("full", "trash-full.ico")):
        reg.put("HKCU", bin_, name, str(icons / f) + ",0")
    saved = BACKUP / "folders.json"
    was = json.loads(saved.read_text(encoding="utf-8")) if saved.exists() else {}
    for name, icon in KNOWN.items():
        d = known_folder(name)
        if not d.is_dir():
            continue
        ini = d / "desktop.ini"
        old = ini.read_bytes() if ini.exists() else None
        if str(ini) not in was:
            was[str(ini)] = None if old is None else base64.b64encode(old).decode()
            saved.write_text(json.dumps(was), encoding="utf-8")
        text = (old or b"").decode("utf-16" if (old or b"")[:2] in (b"\xff\xfe", b"\xfe\xff") else "mbcs", "replace")
        lines = [l for l in text.splitlines() if not l.lower().startswith(("iconresource", "iconfile", "iconindex"))]
        at = next((i for i, l in enumerate(lines) if l.strip().lower() == "[.shellclassinfo]"), None)
        if at is None:
            lines[:0], at = ["[.ShellClassInfo]"], 0
        lines.insert(at + 1, f"IconResource={icons / (icon + '.ico')},0")
        write_ini(ini, "\r\n".join(lines).encode("utf-16"))
    refresh()
    say("folder icons")


def write_ini(ini, data):
    k = ctypes.WinDLL("kernel32")
    k.SetFileAttributesW(str(ini), 0x80)
    try:
        if data is None:
            ini.unlink(missing_ok=True)
        else:
            ini.write_bytes(data)
            k.SetFileAttributesW(str(ini), 0x06)  # hidden, system
            k.SetFileAttributesW(str(ini.parent), k.GetFileAttributesW(str(ini.parent)) | 0x01)  # makes Explorer read it
    except OSError as e:
        say("couldn't change", ini, "-", e)


def refresh():
    shell32.SHChangeNotify(0x08000000, 0, None, None)
    quiet("ie4uinit.exe", "-show")


def start_up(reg):
    exe = APP / "astral.exe"
    reg.put("HKCU", r"Software\Microsoft\Windows\CurrentVersion\Run", "Astral", f'"{exe}"')
    # Windows holds programs back for a while after signing in.
    for name in ("StartupDelayInMSec", "WaitForIdleState"):
        reg.put("HKCU", r"Software\Microsoft\Windows\CurrentVersion\Explorer\Serialize", name, 0)
    # Three fingers change the workspace.
    for name in ("ThreeFingerSlideEnabled", "ThreeFingerTapEnabled"):
        reg.put("HKCU", r"Software\Microsoft\Windows\CurrentVersion\PrecisionTouchPad", name, 0)
    apps = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\Astral"
    un = f'"{APP / "python/python.exe"}" "{APP / "setup.py"}" uninstall'
    for name, v in (("DisplayName", "Astral desktop"), ("DisplayIcon", str(exe)), ("Publisher", "Astral"), ("InstallLocation", str(APP)), ("UninstallString", un), ("NoModify", 1), ("NoRepair", 1)):
        reg.put("HKCU", apps, name, v)
    menu = Path(os.environ["APPDATA"]) / "Microsoft/Windows/Start Menu/Programs"
    menu.mkdir(parents=True, exist_ok=True)
    tool("shortcut", menu / "Astral.lnk", exe, "", exe)
    tool("shortcut", menu / "Astral Files.lnk", APP / "files.exe", "", ROOT / "icons/folder.ico")
    say("starts when you sign in; Astral in the Start menu starts it by hand")


def shell_env():
    env = dict(os.environ, HOME=HOME.as_posix(), PATH=f"{APP / 'bin'};{APP};{os.environ['PATH']}", XDG_CURRENT_DESKTOP="Hyprland")
    env["XDG_RUNTIME_DIR"] = Path(env.get("TEMP", ".")).as_posix()
    return env


def vscode(repo):
    code = next((p for p in (Path(os.environ["LOCALAPPDATA"]) / "Programs/Microsoft VS Code/bin/code.cmd", Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Microsoft VS Code/bin/code.cmd") if p.exists()), None)
    if not code:
        say("VS Code isn't installed: left out (install it, then run this again)")
        return
    for what in (repo / "system/vscode/astral.vsix", "PKief.material-icon-theme"):
        subprocess.run(["cmd", "/c", str(code), "--install-extension", str(what), "--force"], capture_output=True, creationflags=QUIET, timeout=180, check=False)
    for a in (["settings", str(repo / "system/vscode/settings.json")], ["link"]):
        subprocess.run([sys.executable, str(APP / "vscode.py"), *a], check=False)
    say("VS Code: theme, settings and stylesheet")


def recolour(picture):
    """The terminal's and VS Code's colours, from the wallpaper."""
    script = HOME / ".config/quickshell/scripts/wallpaper-apply"
    r = subprocess.run([str(APP / "bin/sh.exe"), script.as_posix(), picture.as_posix()], env=shell_env(), capture_output=True, text=True, encoding="utf-8", errors="replace", creationflags=QUIET, timeout=120, check=False)
    if r.returncode:
        say("colours:", (r.stderr or r.stdout)[-300:])
    else:
        say("colours for the terminal and VS Code")


# ── What needs an administrator ─────────────────────────────────────────────
def my_sid():
    k = ctypes.WinDLL("advapi32")
    k32 = ctypes.WinDLL("kernel32")
    k32.GetCurrentProcess.restype = wintypes.HANDLE
    k.OpenProcessToken.argtypes = [wintypes.HANDLE, wintypes.DWORD, ctypes.POINTER(wintypes.HANDLE)]
    k.GetTokenInformation.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD)]
    k.ConvertSidToStringSidW.argtypes = [ctypes.c_void_p, ctypes.POINTER(wintypes.LPWSTR)]
    t, n = wintypes.HANDLE(), wintypes.DWORD()
    k.OpenProcessToken(k32.GetCurrentProcess(), 8, ctypes.byref(t))
    b = ctypes.create_string_buffer(256)
    k.GetTokenInformation(t, 1, b, 256, ctypes.byref(n))
    s = wintypes.LPWSTR()
    k.ConvertSidToStringSidW(ctypes.cast(b, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.byref(s))
    return s.value


class ExecInfo(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("fMask", wintypes.ULONG), ("hwnd", wintypes.HWND), ("lpVerb", wintypes.LPCWSTR), ("lpFile", wintypes.LPCWSTR), ("lpParameters", wintypes.LPCWSTR),
                ("lpDirectory", wintypes.LPCWSTR), ("nShow", ctypes.c_int), ("hInstApp", wintypes.HINSTANCE), ("lpIDList", ctypes.c_void_p), ("lpClass", wintypes.LPCWSTR), ("hkeyClass", wintypes.HKEY),
                ("dwHotKey", wintypes.DWORD), ("hIcon", wintypes.HANDLE), ("hProcess", wintypes.HANDLE)]


def as_admin(*args):
    line = subprocess.list2cmdline([str(APP / "setup.py"), "system", *map(str, args)])
    e = ExecInfo(cbSize=ctypes.sizeof(ExecInfo), fMask=0x40, lpVerb="runas", lpFile=str(APP / "python/pythonw.exe"), lpParameters=line, nShow=0)
    if not shell32.ShellExecuteExW(ctypes.byref(e)):
        return False
    k = ctypes.WinDLL("kernel32")
    k.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    k.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    k.WaitForSingleObject(e.hProcess, 120000)
    code = wintypes.DWORD(1)
    k.GetExitCodeProcess(e.hProcess, ctypes.byref(code))
    return code.value == 0


POLICY = r"Software\Microsoft\Windows\CurrentVersion\Policies\System"


def policy_access(sid, allow):
    """Lets this user's shell turn Windows' own Super+L off (it's "next layout"
    here) and on again (for Windows' lock)."""
    script = f"""$k=[Microsoft.Win32.Registry]::Users.CreateSubKey('{sid}\\{POLICY}')
$a=$k.GetAccessControl('Access')
$r=New-Object Security.AccessControl.RegistryAccessRule((New-Object Security.Principal.SecurityIdentifier '{sid}'),'SetValue','Allow')
$a.{'AddAccessRule' if allow else 'RemoveAccessRule'}($r) | Out-Null
$k.SetAccessControl($a)
if (-not ${str(allow).lower()}) {{ $k.DeleteValue('DisableLockWorkstation',$false); $k.DeleteValue('DisableTaskMgr',$false) }}"""
    quiet("powershell.exe", "-NoProfile", "-NonInteractive", "-EncodedCommand", base64.b64encode(script.encode("utf-16-le")).decode())


def system(args):
    reg = Registry(SHARED / "backup.json")
    if args.undo:
        reg.restore()
        policy_access(args.sid, False)
        shutil.rmtree(SHARED, ignore_errors=True)
        refresh()
        return
    SHARED.mkdir(parents=True, exist_ok=True)
    repo = Path(args.repo)
    shutil.copytree(repo / "system/icons", SHARED / "icons", dirs_exist_ok=True)
    shutil.copyfile(repo / "system/signin.png", SHARED / "signin.png")
    policy_access(args.sid, True)
    icons, key = SHARED / "icons", r"SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer"
    if not args.no_explorer:
        for n, f in ((0, "file"), (3, "folder"), (4, "folder-open"), (7, "removable"), (8, "drive"), (9, "network"), (15, "computer"), (31, "trash"), (32, "trash-full")):
            reg.put("HKLM", key + r"\Shell Icons", str(n), f"{icons / (f + '.ico')},0")
        drive = os.environ.get("SystemDrive", "C:")[0]
        reg.put("HKLM", key + rf"\DriveIcons\{drive}\DefaultIcon", "", str(icons / "drive.ico"))
    # The sign-in screen's picture: the SDDM one.
    csp = r"SOFTWARE\Microsoft\Windows\CurrentVersion\PersonalizationCSP"
    reg.put("HKLM", csp, "LockScreenImagePath", str(SHARED / "signin.png"))
    reg.put("HKLM", csp, "LockScreenImageUrl", str(SHARED / "signin.png"))
    reg.put("HKLM", csp, "LockScreenImageStatus", 1)
    refresh()


# ── In and out ──────────────────────────────────────────────────────────────
def install(args):
    global SCALE
    repo = Path(args.repo).resolve()
    build = sys.getwindowsversion().build
    if build < 19041:
        sys.exit("Astral needs Windows 10 version 2004 or later.")
    user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-2))  # real sizes, please
    SCALE = scale(args.scale)
    say(f"Windows {build}, {screen()[0]}x{screen()[1]} at {windows_dpi() * 100 // 96}%; the desktop at {SCALE:g}")
    BACKUP.mkdir(parents=True, exist_ok=True)
    reg = Registry(BACKUP / "registry.json")
    link_tools()
    shutil.copytree(repo / "system/icons", ROOT / "icons", dirs_exist_ok=True)
    copy_home(repo / "home", args.reset)
    picture = wallpaper_links()
    mine = HOME / ".config/astral/astral.json"
    prefs = json.loads(mine.read_text(encoding="utf-8")) if mine.exists() else {}
    if args.scale:
        prefs["scale"] = args.scale
    mine.write_text(json.dumps(prefs, indent=2) + "\n", encoding="utf-8")
    parts = [("fonts", lambda: fonts(reg)), ("pointer", lambda: cursors(reg, repo)), ("colours", lambda: colours(reg)), ("background", lambda: background(reg, picture)), ("start-up", lambda: start_up(reg))]
    if not args.no_explorer:
        parts.append(("folder icons", lambda: explorer_icons(reg, repo)))
    if not args.no_vscode:
        parts.append(("VS Code", lambda: vscode(repo)))
    parts.append(("recolouring", lambda: recolour(picture)))
    failed = []
    for name, do in parts:
        try:
            do()
        except Exception as e:  # one part missing is better than half a desktop
            failed.append(name)
            say(f"{name} failed: {type(e).__name__}: {e}")
    if not args.no_admin:
        say("Windows will now ask for an administrator: Super+L, drive and folder icons, the sign-in picture")
        if as_admin("--sid", my_sid(), "--repo", repo, *(["--no-explorer"] if args.no_explorer else [])):
            (BACKUP / "admin").write_text("1")
            say("administrator part done")
        else:
            say("administrator part left out")
    if not args.no_start:
        # By way of Explorer, so that it runs as you even from an administrator's window.
        subprocess.Popen(["explorer.exe", str(APP / "astral.exe")])
    print("\n  Done." + (" Without: " + ", ".join(failed) + "." if failed else "") + "\n  Super+M quits the shell and gives Windows back; uninstall.cmd undoes everything.\n")
    return 1 if failed else 0


def uninstall(_):
    user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-2))
    print("\n  Taking Astral off...")
    stop()
    if (APP / "vscode.py").exists():
        for a in ("unlink", "unsettings"):
            subprocess.run([sys.executable, str(APP / "vscode.py"), a], check=False)
        code = Path(os.environ["LOCALAPPDATA"]) / "Programs/Microsoft VS Code/bin/code.cmd"
        if code.exists():
            subprocess.run(["cmd", "/c", str(code), "--uninstall-extension", "local.wallpaper-theme"], capture_output=True, creationflags=QUIET, timeout=120, check=False)
    reg = Registry(BACKUP / "registry.json")
    for at in list(reg.was):
        if r"CurrentVersion\Fonts|" in at:
            v = reg.read(*at.split("|"))
            if v:
                ctypes.WinDLL("gdi32").RemoveFontResourceW(v[0])
    reg.restore()
    v = reg.read("HKCU", r"Control Panel\Cursors", "CursorBaseSize")
    apply_cursors(v[0] if v else 32)
    w = reg.read("HKCU", r"Control Panel\Desktop", "WallPaper")
    user32.SystemParametersInfoW(0x0014, 0, w[0] if w else "", 3)
    out = ctypes.c_size_t()
    user32.SendMessageTimeoutW(0xFFFF, 0x001A, 0, ctypes.c_wchar_p("ImmersiveColorSet"), 2, 500, ctypes.byref(out))
    folders = BACKUP / "folders.json"
    if folders.exists():
        for ini, old in json.loads(folders.read_text(encoding="utf-8")).items():
            write_ini(Path(ini), None if old is None else base64.b64decode(old))
    if (BACKUP / "admin").exists():
        say("Windows will ask for an administrator, to undo that part too")
        if not as_admin("--undo", "--sid", my_sid()):
            say("left as it is: the sign-in picture, drive icons, Super+L's permission. Run this again to undo it.")
            return 1
    kept = remove_files()
    for f in (Path(os.environ["LOCALAPPDATA"]) / "Microsoft/Windows/Fonts").glob("Astral-*.ttf"):
        try:
            f.unlink()
        except OSError:  # in use until you sign out
            pass
    for n in ("Astral.lnk", "Astral Files.lnk"):
        (Path(os.environ["APPDATA"]) / "Microsoft/Windows/Start Menu/Programs" / n).unlink(missing_ok=True)
    shutil.rmtree(Path(os.environ["LOCALAPPDATA"]) / "Microsoft/Windows Terminal/Fragments/Astral", ignore_errors=True)
    refresh()
    compiled = Path(os.environ["LOCALAPPDATA"]) / "quickshell"  # Qt's cache of the shell's QML
    for d in ("astral", "files"):
        shutil.rmtree(compiled / d, ignore_errors=True)
    if compiled.exists() and not any(compiled.iterdir()):
        compiled.rmdir()
    for d in ("backup", "cursors", "icons"):
        shutil.rmtree(ROOT / d, ignore_errors=True)
    # This program sits in the folder: it goes once we're out of it.
    subprocess.Popen(f'cmd /c for /l %i in (1,1,10) do if exist "{APP}" (ping -n 3 127.0.0.1 >nul & rmdir /s /q "{APP}" 2>nul & rmdir "{ROOT}" 2>nul)', creationflags=QUIET, cwd=os.environ.get("TEMP"))
    print("\n  Done. Windows is as it was." + (f"\n  Settings you changed are in {kept}." if kept else "") + "\n")
    return 0


def remove_files():
    """Our files go, yours come back; ours that you changed are put aside."""
    listed, aside = BACKUP / "files.json", ROOT / "kept"
    ours = json.loads(listed.read_text(encoding="utf-8")) if listed.exists() else {}
    dirs, kept = set(), False
    made = {".config/hypr/colors.lua", ".config/hypr/colors.conf", ".config/kitty/colors.conf", ".config/quickshell/colors/Colors.json", ".config/cava/config"}  # from the wallpaper
    for rel, was in ours.items():
        f = HOME / rel
        dirs.update(f.parents)
        if not f.exists():
            continue
        if digest(f.read_bytes()) != was and not rel.startswith(".cache/") and rel not in made and f.name != "qmldir":
            (aside / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(f, aside / rel)
            kept = True
        f.unlink()
    for rel in (".config/.astral", ".cache/astral", ".cache/quickshell", ".vscode/extensions/local.wallpaper-theme-1.0.0"):  # made by the shell as it runs
        shutil.rmtree(HOME / rel, ignore_errors=True)
    for f in (".cache/current_wallpaper", ".cache/current_wallpaper_source"):
        for end in ("", ".link"):
            (HOME / (f + end)).unlink(missing_ok=True)
    for q in (HOME / ".config/quickshell").rglob("qmldir") if (HOME / ".config/quickshell").exists() else ():
        q.unlink()
        dirs.update(q.parents)
    (HOME / ".config/astral/astral.json").unlink(missing_ok=True)
    for d in sorted((d for d in dirs if HOME in d.parents), key=lambda d: -len(d.parts)):
        try:
            d.rmdir()  # only if empty
        except OSError:
            pass
    old = BACKUP / "files"
    if old.exists():
        shutil.copytree(old, HOME, dirs_exist_ok=True)
    return aside if kept else None


def main():
    p = argparse.ArgumentParser(prog="setup")
    s = p.add_subparsers(dest="what", required=True)
    a = s.add_parser("install")
    a.add_argument("repo")
    a.add_argument("--scale", type=float, default=0, help="pixels per unit; the Linux desktop is 1.6 on 2560x1600 (default: the same proportions)")
    for flag, text in (("--no-admin", "skip what needs an administrator"), ("--no-vscode", "leave VS Code alone"), ("--no-explorer", "leave Explorer's icons alone"), ("--reset", "overwrite settings changed since the last install"), ("--no-start", "don't start the desktop now")):
        a.add_argument(flag, action="store_true", help=text)
    s.add_parser("uninstall")
    s.add_parser("stop")
    a = s.add_parser("system")
    a.add_argument("--undo", action="store_true")
    a.add_argument("--sid", required=True)
    a.add_argument("--repo")
    a.add_argument("--no-explorer", action="store_true")
    args = p.parse_args()
    return {"install": install, "uninstall": uninstall, "stop": stop, "system": system}[args.what](args) or 0


SCALE = 1.6
if __name__ == "__main__":
    sys.exit(main())
