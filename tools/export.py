#!/usr/bin/env python3
"""Run on the Linux desktop: copies its theme into home/ and system/.

Everything comes from the live files, so run it again after changing the
theme. Secrets and notes stay behind (see SKIP and clean_*).
"""
import json, os, pathlib, re, shutil, subprocess, sys, zipfile

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import ico

HOME = pathlib.Path.home()
REPO = pathlib.Path(__file__).resolve().parent.parent
OUT = REPO / "home"
SYS = REPO / "system"
CONF, CACHE, DATA = HOME / ".config", HOME / ".cache", HOME / ".local/share"

# Notes are nobody's theme; the rest means nothing on Windows.
SKIP = {".git", "firefox-profile", "__pycache__", "node_modules", ".gitignore", "notes.conf", "notepad.conf", "calendar_notes.conf", "packaging", "install.sh", "venv", ".venv"}


def tree(src, dst, skip=SKIP):
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(src, dst, ignore=lambda d, names: [n for n in names if n in skip or n.endswith((".pyc", ".log")) or ".bak" in n])


def text(path, edit):
    path.write_text(edit(path.read_text()))


# A key written into the code as a default is still a key.
SECRET = re.compile(r"""(\b\w*(?:api_?key|token|secret|password|cookie)\w*["']?\s*[:=]\s*)"[A-Za-z0-9_\-]{16,}\"""", re.I)


def shell():
    tree(CONF / "quickshell", OUT / ".config/quickshell")
    tree(CONF / "hypr", OUT / ".config/hypr")
    for p in (OUT / ".config").rglob("*"): # the home folder's name is no part of the theme
        if p.is_file() and p.suffix in (".lua", ".json", ".conf", ".css", ".qml", ".sh", ".py", ""):
            try:
                t = p.read_text()
            except UnicodeDecodeError:
                continue
            new = SECRET.sub(r'\1""', t.replace(str(HOME), "~"))
            if new != t:
                p.write_text(new)
    tree(CONF / "kitty", OUT / ".config/kitty")
    (OUT / ".config/cava").mkdir(parents=True, exist_ok=True)
    shutil.copy2(CONF / "cava/config", OUT / ".config/cava/config")
    pet = OUT / ".config/quickshell/pet.json"
    if pet.exists():
        def clean(t):
            d = json.loads(t)
            d["recent"] = [r for r in d.get("recent", []) if r.get("type") == "cmd" and "trick:" in r.get("key", "")]
            return json.dumps(d, indent=4) + "\n"
        text(pet, clean)


# Changes too small for a file of their own in overlay/.
PATCHES = {
    # Windows programs draw their own tray menus.
    ".config/quickshell/Widgets/Tray.qml": [("contextMenu.toggle(modelData.menu, Services.BarLayout.along(this, width / 2, height / 2))", "modelData.display(null, 0, 0)")],
    ".config/quickshell/modules/edgeline/TrayPane.qml": [("pane.openMenu(trayItem.modelData);", "trayItem.modelData.display(null, 0, 0);")],
}


def windows():
    """What Windows needs instead of the original."""
    for t in ("templates", "overrides"):
        tree(CONF / "matugen" / t, OUT / ".config/matugen" / t)
    for f in (REPO / "overlay").rglob("*"):
        if f.is_file():
            to = OUT / f.relative_to(REPO / "overlay")
            to.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(f, to)
    for name, changes in PATCHES.items():
        for old, new in changes:
            t = (OUT / name).read_text()
            if old not in t and new not in t:
                sys.exit(f"{name} changed: adapt PATCHES in {__file__}")
            (OUT / name).write_text(t.replace(old, new))


def vscode():
    ext = next(iter(sorted((HOME / ".vscode/extensions").glob("local.wallpaper-theme-*"))), None)
    dst = SYS / "vscode"
    shutil.rmtree(dst, ignore_errors=True)
    if not ext:
        return
    dst.mkdir(parents=True)
    pkg = json.loads((ext / "package.json").read_text())
    pkg.pop("__metadata", None)
    manifest = f"""<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
<Metadata><Identity Language="en-US" Id="{pkg['name']}" Version="{pkg['version']}" Publisher="{pkg.get('publisher', 'local')}"/><DisplayName>{pkg.get('displayName', pkg['name'])}</DisplayName><Description xml:space="preserve"></Description></Metadata>
<Installation><InstallationTarget Id="Microsoft.VisualStudio.Code"/></Installation><Dependencies/>
<Assets><Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true"/></Assets></PackageManifest>"""
    types = '<?xml version="1.0" encoding="utf-8"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">' + "".join(f'<Default Extension="{e}" ContentType="{t}"/>' for e, t in (("json", "application/json"), ("css", "text/css"), ("vsixmanifest", "text/xml"))) + "</Types>"
    with zipfile.ZipFile(dst / "astral.vsix", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", types)
        z.writestr("extension.vsixmanifest", manifest)
        z.writestr("extension/package.json", json.dumps(pkg, indent=2))
        for f in (ext / "themes").glob("*.json"):
            z.write(f, "extension/themes/" + f.name)
        if (ext / "desktop.css").exists():
            css = (ext / "desktop.css").read_text().replace("Loaded by a <link> that /usr/local/bin/vscode-desktop-css adds to VS Code's page.", "Loaded by a <link> that vscode.py adds to VS Code's page.")
            z.writestr("extension/desktop.css", css)
    shutil.copy2(CONF / "matugen/templates/vscode-theme.json", OUT / ".config/matugen/templates/vscode-theme.json")
    live = CONF / "Code/User/settings.json"
    if live.exists():
        try:
            s = json.loads(live.read_text())
        except json.JSONDecodeError: # comments
            return
        keep = {k: v for k, v in s.items() if k.startswith(("workbench.colorTheme", "workbench.iconTheme", "workbench.tree", "workbench.experimental", "workbench.modernUI", "editor.font", "editor.line", "editor.cursor", "editor.smooth", "editor.minimap", "editor.padding", "editor.guides", "editor.bracket", "editor.stickyScroll", "editor.renderWhitespace", "workbench.list", "workbench.reduce", "workbench.fontAliasing", "workbench.startupEditor", "workbench.secondarySideBar", "window.title", "window.menu", "window.command", "terminal.integrated.font", "terminal.integrated.cursor"))}
        (dst / "settings.json").write_text(json.dumps(keep, indent=2) + "\n")


def state():
    dst = OUT / ".cache/quickshell"
    shutil.rmtree(OUT / ".cache", ignore_errors=True)
    dst.mkdir(parents=True)
    s = json.loads((CACHE / "quickshell/settings.json").read_text())
    for k in list(s):
        if re.search("key|token|secret|password", k, re.I):
            s[k] = ""
        elif isinstance(s[k], str):
            s[k] = s[k].replace(str(HOME), "~")
    (dst / "settings.json").write_text(json.dumps(s, indent=2) + "\n")
    for f in ("desktop-theme.frag", "wallpaper-palettes.json"):
        if (CACHE / "quickshell" / f).exists():
            shutil.copy2(CACHE / "quickshell" / f, dst / f)
            text(dst / f, lambda t: t.replace(str(HOME), "~"))
    papers = OUT / "Pictures/wallpapers"
    tree(HOME / "Pictures/wallpapers", papers)
    now = (CACHE / "current_wallpaper_source").resolve()
    (OUT / ".cache/current_wallpaper.name").write_text(now.name + "\n")


# What fontconfig makes of the families the shell asks for, Windows is told.
STYLES = {"Regular", "Medium", "SemiBold", "Bold", "Italic", "Bold Italic", "BoldItalic", "Medium Italic"}
HEAVY = {"Regular", "Bold"} # 15 MB each
FAMILIES = ["Adwaita Sans", "JetBrainsMono Nerd Font", "Noto Sans", "Noto Serif", "Symbols Nerd Font", "Iosevka Nerd Font", "DejaVu Sans"]
ALIASES = {"monospace": "JetBrainsMono Nerd Font", "sans-serif": "Adwaita Sans", "sans": "Adwaita Sans", "serif": "Noto Serif",
           "JetBrains Mono": "JetBrainsMono Nerd Font", "Inter": "Adwaita Sans", "Material Design Icons": "Adwaita Sans", "Fragile Bombers": "Adwaita Sans",
           "ESPACION": "Orbitron", "Noto Serif CJK JP": "Zen Old Mincho", "Noto Serif CJK SC": "Zen Old Mincho", "Noto Sans CJK JP": "Yu Gothic UI"}


def fonts():
    dst = OUT / ".local/share/fonts"
    shutil.rmtree(dst, ignore_errors=True)
    dst.mkdir(parents=True)
    for f in (DATA / "fonts").rglob("*"):
        if f.suffix.lower() in (".ttf", ".otf", ".ttc"):
            shutil.copy2(f, dst / f.name)
    for family in FAMILIES:
        out = subprocess.run(["fc-list", family, "file", "style", "family"], capture_output=True, text=True).stdout
        for line in out.splitlines():
            file, _, rest = line.partition(": ")
            style = (re.search(r"style=([^:]*)", rest) or [None, "Regular"])[1].split(",")
            fams = rest.split(":")[0].split(",")
            if family in fams and style[0] in (HEAVY if family.startswith("Iosevka") else STYLES):
                shutil.copy2(file, dst / pathlib.Path(file).name)
    try:
        import fontTools  # noqa: F401
        subprocess.run([sys.executable, str(REPO / "tools/static_fonts.py"), str(dst)], check=True, stdout=subprocess.DEVNULL)
    except ImportError:
        print("no fonttools: the variable fonts stay as they are, and Windows may miss their bold")
    (dst / "aliases.json").write_text(json.dumps(ALIASES, indent=2) + "\n")


def icons():
    for theme in ("Astral-Icons", "candy-icons"):
        src, dst = DATA / "icons" / theme, OUT / ".local/share/icons" / theme
        shutil.rmtree(dst, ignore_errors=True)
        links, seen = [], set()
        for f in sorted(src.rglob("*"), key=lambda f: (str(f).lower(), str(f).swapcase())):
            rel = f.relative_to(src)
            if ".git" in rel.parts or f.is_dir():
                continue
            if str(rel).lower() in seen: # text-x-R.svg beside text-x-r.svg: one file on Windows
                continue
            seen.add(str(rel).lower())
            if f.is_symlink():
                to = f.resolve()
                if to.is_file() and src.resolve() in to.parents and f.suffix in (".svg", ".png"):
                    links.append(f"{f.stem}\t{to.relative_to(src.resolve()).as_posix()}")
            elif f.suffix in (".svg", ".png", ".theme") or f.name.startswith(("LICENSE", "COPYING")):
                (dst / rel).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(f, dst / rel)
        (dst / "links.tsv").write_text("\n".join(dict.fromkeys(links)) + "\n")
    # Explorer's
    places, dst = DATA / "icons/Astral-Icons/Places/48", SYS / "icons"
    shutil.rmtree(dst, ignore_errors=True)
    dst.mkdir(parents=True)
    names = {"folder": ["folder"], "folder-open": ["folder-open", "folder"], "home": ["user-home"], "desktop": ["user-desktop"], "documents": ["folder-documents"], "downloads": ["folder-download"],
             "music": ["folder-music"], "pictures": ["folder-pictures"], "videos": ["folder-videos"], "trash": ["user-trash"], "trash-full": ["user-trash-full", "user-trash"],
             "computer": ["computer"], "network": ["folder-network", "network-workgroup"], "drive": ["drive-harddisk"], "removable": ["drive-removable-media"], "file": ["text-x-generic"]}
    for name, tries in names.items():
        for t in tries:
            found = [p for r in (DATA / "icons/Astral-Icons", DATA / "icons/candy-icons") for p in sorted(r.rglob(t + ".svg"), key=lambda p: "16" in p.parts)]
            if found:
                (dst / (name + ".ico")).write_bytes(ico.ico([(s, ico.render(str(found[0]), s)) for s in ico.SIZES]))
                break
        else:
            print("no icon for", name)


def signin():
    SYS.mkdir(parents=True, exist_ok=True)
    shutil.copyfile("/usr/share/sddm/themes/astral/background.png", SYS / "signin.png")


# Xcursor files as they are; the installer makes .ani files of them at the
# size this screen needs (tools/cursors.py).
CURSORS = ["left_ptr", "pointer", "text", "wait", "progress", "crosshair", "not-allowed", "help", "ew-resize", "ns-resize", "nwse-resize", "nesw-resize", "move"]


def cursors():
    dst = SYS / "cursors"
    shutil.rmtree(dst, ignore_errors=True)
    dst.mkdir(parents=True)
    for c in CURSORS:
        shutil.copyfile((DATA / "icons/Astral-Comet/cursors" / c).resolve(), dst / c)
    shutil.copy2(DATA / "icons/Astral-Comet/LICENSE", dst / "LICENSE")


if __name__ == "__main__":
    parts = {f.__name__: f for f in (signin, shell, windows, state, fonts, icons, cursors, vscode)}
    for name in sys.argv[1:] or parts:
        parts[name]()
        print(name, "done")
    for p in OUT.rglob("*"):
        if p.is_file() and p.suffix in (".lua", ".json", ".conf", ".css", ".qml", ".sh", ".py", ".toml", ".js", ".go", ""):
            t = p.read_text(errors="ignore")
            if SECRET.search(t) or str(HOME) in t:
                sys.exit(f"{p}: something private is left in it")
