#!/usr/bin/env python3
"""Draws preview.jpg for themes that have none, as the shell itself would draw
them (docs/themes.md).

previews.py [--app DIR] [--home DIR] [--all] [THEME...]

DIR is where Astral is installed, and the home folder it uses. A THEME is a
theme's folder; without any, it's the ones in themes/. The colours of the
desktop in that home folder change while this runs and are put back; don't run
it while the desktop is on.
"""
import argparse
import json
import os
import pathlib
import shutil
import subprocess
import sys

TOOLS = pathlib.Path(__file__).resolve().parent
P = argparse.ArgumentParser()
P.add_argument("--app", type=pathlib.Path, default=pathlib.Path(os.environ.get("LOCALAPPDATA", ".")) / "Astral/app")
P.add_argument("--home", type=pathlib.Path, default=pathlib.Path.home())
P.add_argument("--all", action="store_true", help="those that have one, too")
P.add_argument("theme", nargs="*", type=pathlib.Path)
A = P.parse_args()

QUIET = 0x08000000  # CREATE_NO_WINDOW
SHELL = A.home / ".config/quickshell"
KEEP = [SHELL / "colors/Colors.json", SHELL / "palette.json", *(A.home / ".cache" / n for n in ("current_wallpaper", "current_wallpaper.link", "current_wallpaper_source", "current_wallpaper_source.link"))]
# Names nobody: some styles write the user's on the wallpaper.
ENV = dict(os.environ, ASTRAL_HOME=A.home.as_posix(), HOME=A.home.as_posix(), ASTRAL_ANONYMOUS="1", ASTRAL_INSTANCE="previews", ASTRAL_NO_SCALE="1",
           PATH=f"{A.app / 'bin'};{A.app};{os.environ['PATH']}", BB_OVERRIDE_APPLETS=";ln;readlink;df;pgrep;pkill;kill;killall;nice")


def groups():
    """Themes that share a wallpaper and its colours are drawn in one go."""
    out = {}
    for d in A.theme or sorted(p.parent for p in (TOOLS.parent / "themes").glob("*/theme.json")):
        m = json.loads((d / "theme.json").read_text(encoding="utf-8"))
        if (d / "preview.jpg").exists() and not A.all:
            continue
        wall = next((w for w in (d / m.get("wallpaper", "-"), A.home / "Pictures/wallpapers" / m.get("wallpaper", "-")) if w.is_file()), None)
        out.setdefault((wall, m.get("mode", "dark"), m.get("scheme", "smart"), m.get("contrast", 0)), []).append((m.get("style", ""), (d / "preview.jpg").resolve()))
    return out


def main():
    was = {f: f.read_bytes() for f in KEEP if f.exists()}
    page = SHELL / "Previews.qml"
    shutil.copyfile(TOOLS / "previews.qml", page)
    try:
        for (wall, mode, scheme, contrast), jobs in groups().items():
            (SHELL / "palette.json").write_text(json.dumps({"contrast": contrast, "mode": mode, "scheme": "scheme-" + scheme}), encoding="utf-8")
            if wall:
                subprocess.run([str(A.app / "bin/sh.exe"), (SHELL / "scripts/wallpaper-apply").as_posix(), wall.as_posix()], env=ENV, creationflags=QUIET, check=True, timeout=120)
            files = [(s, f, f.with_suffix(".tmp.jpg")) for s, f in jobs]
            run = subprocess.run([str(A.app / "astral.exe"), "-p", str(page)], env=dict(ENV, ASTRAL_PREVIEWS=";".join(f"{s}={t.as_posix()}" for s, _, t in files)), creationflags=QUIET, timeout=60 + 5 * len(jobs), check=False, capture_output=True, text=True, encoding="utf-8", errors="replace")
            for s, f, t in files:
                if t.exists():
                    os.replace(t, f)
                    print("drew", s or "plain", f.stat().st_size // 1024, "KB", flush=True)
                else:
                    print("NOT drawn:", s, run.stderr[-600:], flush=True)
    finally:
        page.unlink(missing_ok=True)
        for f, data in was.items():
            f.write_bytes(data)


if __name__ == "__main__":
    sys.exit(main())
