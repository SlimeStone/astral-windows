#!/usr/bin/env python3
"""Makes AstralSetup.exe, the one file to put in a release: the setup program
(host/src/installer.cpp), then a zip of all it installs, then where that is and
its checksum.

installer.py --build DIR [--zip dist/astral-windows-x64.zip] [--out dist/AstralSetup.exe]
"""
import argparse
import hashlib
import pathlib
import struct
import tempfile
import zipfile

REPO = pathlib.Path(__file__).resolve().parent.parent
P = argparse.ArgumentParser()
P.add_argument("--build", required=True, type=pathlib.Path, help="where astral-setup.exe was built")
P.add_argument("--zip", type=pathlib.Path, default=REPO / "dist/astral-windows-x64.zip")
P.add_argument("--repo", type=pathlib.Path, default=REPO, help="the folder with home, system and themes")
P.add_argument("--out", type=pathlib.Path, default=REPO / "dist/AstralSetup.exe")
A = P.parse_args()
STORED = {".jpg", ".jpeg", ".png", ".webp", ".gif", ".mp4", ".webm", ".mp3", ".ogg", ".vsix", ".zip", ".woff2"}  # packed already


def add(z, name, data):
    info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
    info.external_attr = 0o644 << 16
    info.compress_type = zipfile.ZIP_STORED if pathlib.PurePath(name).suffix.lower() in STORED else zipfile.ZIP_DEFLATED
    z.writestr(info, data, compresslevel=9)


stub = (A.build / "astral-setup.exe").read_bytes()
for form in {str(pathlib.Path.home()), pathlib.Path.home().as_posix()}:  # compilers write the builder's folders into programs
    stub = stub.replace(form.encode(), b"/" + b"-" * (len(form.encode()) - 1))

A.out.parent.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryFile() as t:
    with zipfile.ZipFile(t, "w") as z:
        with zipfile.ZipFile(A.zip) as app:
            for i in app.infolist():
                if not i.is_dir():
                    add(z, i.filename, app.read(i))
        for part in ("home", "system", "themes"):
            for f in sorted(p for p in (A.repo / part).rglob("*") if p.is_file()):
                add(z, f.relative_to(A.repo).as_posix(), f.read_bytes())
        entries = len(z.namelist())
    size, sha = t.tell(), hashlib.sha256()
    t.seek(0)
    whole = hashlib.sha256(stub)
    with A.out.open("wb") as out:
        out.write(stub)
        while block := t.read(1 << 20):
            sha.update(block)
            whole.update(block)
            out.write(block)
        tail = struct.pack("<8sQQ32s", b"ASTRALS1", size, entries, sha.digest())  # struct Tail
        whole.update(tail)
        out.write(tail)
print(f"{A.out}: {A.out.stat().st_size / 1e6:.0f} MB, {entries} files")
print("sha256", whole.hexdigest())
