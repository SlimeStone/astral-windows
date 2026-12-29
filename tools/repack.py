#!/usr/bin/env python3
"""Puts freshly built programs, and the installer's scripts, into the zip that
install.cmd unpacks. Everything else in it stays, so this needs none of what
package.py collects.

repack.py --build DIR [--zip dist/astral-windows-x64.zip]
"""
import argparse
import os
import pathlib
import zipfile

TOOLS = pathlib.Path(__file__).resolve().parent
P = argparse.ArgumentParser()
P.add_argument("--build", required=True, type=pathlib.Path)
P.add_argument("--zip", type=pathlib.Path, default=TOOLS.parent / "dist/astral-windows-x64.zip")
A = P.parse_args()

NEW = {"app/astral.exe": A.build / "astral.exe", "app/bin/astral-tool.exe": A.build / "astral-tool.exe", **{f"app/{n}": TOOLS / n for n in ("setup.py", "cursors.py", "vscode.py")}}


def anonymous(data):
    """Compilers write the builder's own folders into programs, for their messages."""
    home = pathlib.Path.home()
    for form in {str(home), home.as_posix()}:
        data = data.replace(form.encode(), b"/" + b"-" * (len(form.encode()) - 1))
    return data


out = A.zip.with_suffix(".new")
with zipfile.ZipFile(A.zip) as old, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    missing = NEW.keys() - set(old.namelist())
    if missing:
        raise SystemExit(f"not in {A.zip}: {', '.join(sorted(missing))}")
    for i in old.infolist():
        data = old.read(i)
        if i.filename in NEW:
            data = NEW[i.filename].read_bytes()
            if i.filename.endswith(".exe"):
                data = anonymous(data)
            print("replaced", i.filename, len(data))
        info = zipfile.ZipInfo(i.filename, i.date_time)
        info.compress_type, info.external_attr = zipfile.ZIP_DEFLATED, i.external_attr
        z.writestr(info, data, compresslevel=9)
os.replace(out, A.zip)
