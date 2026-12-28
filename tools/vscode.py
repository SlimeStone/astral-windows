"""The desktop's look in VS Code: the stylesheet beside the theme, linked into
VS Code's window page, and the settings that go with it.

vscode.py link [--quiet]        add the link (safe to repeat; an update of VS Code drops it)
vscode.py unlink                put VS Code's own page back
vscode.py settings FILE         add FILE's settings to the user's (what they had is kept in the backup)
vscode.py unsettings            undo that

Only a <link> is added; no script runs. VS Code checks the page against a
checksum in product.json and warns when they differ, so that one is updated too.
"""
import base64
import hashlib
import json
import os
import re
import sys
from pathlib import Path

HOME = Path(os.environ.get("USERPROFILE") or Path.home())
LOCAL = Path(os.environ.get("LOCALAPPDATA", ""))
ROAMING = Path(os.environ.get("APPDATA", ""))
BACKUP = LOCAL / "Astral/backup/vscode.json"
CSS = HOME / ".vscode/extensions/local.wallpaper-theme-1.0.0/desktop.css"
KEY = "vs/code/electron-browser/workbench/workbench.html"
MARK = "<!-- astral-css -->"


def apps():
    roots = [LOCAL / "Programs/Microsoft VS Code", Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Microsoft VS Code"]
    for r in roots:
        # Newer builds keep the program in a folder named after the commit.
        yield from (p for p in [r / "resources/app", *r.glob("*/resources/app")] if (p / "product.json").exists())


def write(path, data):
    tmp = path.with_name(path.name + ".astral")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def link(on):
    done = False
    for app in apps():
        page, product = app / "out" / KEY, app / "product.json"
        try:
            html, info = page.read_bytes().decode(), product.read_bytes().decode()
            new = re.sub(r"[^\n]*" + MARK + r"\r?\n", "", html)
            if on:
                if new.count("\t</head>") != 1:
                    print("VS Code's page has changed; it was left alone")
                    continue
                href = "vscode-file://vscode-app/" + CSS.as_posix().replace(" ", "%20")
                new = new.replace("\t</head>", f'\t\t<link rel="stylesheet" href="{href}">{MARK}\n\t</head>')
            digest = base64.b64encode(hashlib.sha256(new.encode()).digest()).decode().rstrip("=")
            info2, n = re.subn(r'("%s":\s*")[^"]*(")' % re.escape(KEY), lambda m: m[1] + digest + m[2], info)
            if n != 1:
                print("VS Code's checksum wasn't found; it was left alone")
                continue
            if new != html:
                write(page, new.encode())
            if info2 != info:
                write(product, info2.encode())
            done = True
        except (OSError, UnicodeDecodeError) as e:
            print("VS Code couldn't be changed:", e)
    return done


def plain(text):
    """JSON without VS Code's comments and trailing commas."""
    out = re.sub(r'("(?:\\.|[^"\\])*")|//[^\n]*|/\*.*?\*/', lambda m: m[1] or "", text, flags=re.S)
    return re.sub(r'("(?:\\.|[^"\\])*")|,(?=\s*[}\]])', lambda m: m[1] or "", out)


def settings(source):
    user = ROAMING / "Code/User/settings.json"
    old = user.read_text(encoding="utf-8-sig") if user.exists() else ""
    try:
        now = json.loads(plain(old)) if old.strip() else {}
    except json.JSONDecodeError as e:
        print("VS Code's settings.json couldn't be read, so it was left alone:", e)
        return
    ours = json.loads(Path(source).read_text(encoding="utf-8"))
    if not BACKUP.exists():
        BACKUP.parent.mkdir(parents=True, exist_ok=True)
        BACKUP.write_text(json.dumps({"existed": user.exists(), "text": old, "ours": ours}), encoding="utf-8")
    now.update(ours)
    user.parent.mkdir(parents=True, exist_ok=True)
    write(user, json.dumps(now, indent=4, ensure_ascii=False).encode())


def unsettings():
    if not BACKUP.exists():
        return
    was, user = json.loads(BACKUP.read_text(encoding="utf-8")), ROAMING / "Code/User/settings.json"
    if user.exists():
        try:
            now, before = json.loads(plain(user.read_text(encoding="utf-8-sig"))), json.loads(plain(was["text"]) or "{}")
        except json.JSONDecodeError:
            return
        for k, v in was["ours"].items():
            if now.get(k) == v: # theirs since, if it differs
                now.pop(k)
                if k in before:
                    now[k] = before[k]
        # Nothing of their own since: their file, comments and all.
        text = was["text"] if now == before and was["existed"] else json.dumps(now, indent=4, ensure_ascii=False)
        write(user, text.encode())
    BACKUP.unlink()


what = sys.argv[1] if len(sys.argv) > 1 else ""
if "--quiet" in sys.argv:
    sys.stdout = open(os.devnull, "w")
if what == "link":
    if CSS.exists():
        link(True)
elif what == "unlink":
    link(False)
elif what == "settings":
    settings(sys.argv[2])
elif what == "unsettings":
    unsettings()
else:
    print(__doc__)
