#!/usr/bin/env python3
"""Collects everything the Windows side needs into one folder.

package.py --build DIR --qt DIR --llvm DIR --busybox FILE --matugen FILE --jq FILE --python ZIP --out DIR
"""
import argparse, pathlib, re, shutil, subprocess, zipfile

P = argparse.ArgumentParser()
for o in ("matugen", "jq", "build", "qt", "llvm", "busybox", "python", "out", "zip"):
    P.add_argument("--" + o, required=o != "zip", type=lambda p: pathlib.Path(p).expanduser())
A = P.parse_args()
OUT = A.out

PLUGINS = ["platforms/qwindows", "iconengines/qsvgicon", "imageformats/*", "sqldrivers/qsqlite", "tls/qschannelbackend",
           "tls/qcertonlybackend", "multimedia/ffmpegmediaplugin", "multimedia/windowsmediaplugin", "networkinformation/qnetworklistmanager"]
QML = ["QtCore", "QtQml", "QtMultimedia", "Qt5Compat", "Qt/labs/folderlistmodel", "QtQuick"]
SKIP_QML = {"Imagine", "Material", "Universal", "FluentWinUI3", "Windows", "macOS", "iOS", "designer", "Dialogs", "NativeStyle", "VirtualKeyboard",
            "tooling", "XmlListModel", "LocalStorage", "Pdf", "Scene3D", "Scene2D", "Particles", "VectorImage", "StyleKit"}
# The names astral-tool answers to; the installer links them.
TOOLS = """qs quickshell hyprctl nmcli cava screenshot screenrecord wf-recorder notify-send wl-copy wl-paste cliphist brightnessctl systemctl loginctl rfkill
xdg-open nautilus kitty brave-origin brave t3code astral-launch df pgrep pkill killall pactl wpctl playerctl faillock setsid ln readlink
zenity checkupdates yay hyprsunset gio matugen nice ionice""".split()


def copy(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


if OUT.exists():
    shutil.rmtree(OUT)
OUT.mkdir(parents=True)
for f in ("astral.exe", "lua.exe", "luac.exe"):
    copy(A.build / f, OUT / ("bin" if f != "astral.exe" else "") / f)
copy(A.build / "astral-tool.exe", OUT / "bin/astral-tool.exe")
for n in ("busybox", "sh", "bash"):
    copy(A.busybox, OUT / f"bin/{n}.exe")
copy(A.matugen, OUT / "bin/matugen-core.exe")
copy(A.jq, OUT / "bin/jq.exe")
for f in ("setup.py", "cursors.py", "vscode.py"):
    copy(pathlib.Path(__file__).parent / f, OUT / f)
(OUT / "bin/names.txt").write_text("\n".join(TOOLS) + "\n")
for p in PLUGINS:
    for f in A.qt.glob("plugins/" + p + ".dll"):
        copy(f, OUT / f.relative_to(A.qt))
for m in QML:
    for f in (A.qt / "qml" / m).rglob("*"):
        rel = f.relative_to(A.qt)
        if f.is_file() and not SKIP_QML & set(rel.parts) and f.suffix not in (".qmltypes", ".pdb", ".a"):
            copy(f, OUT / rel)
(OUT / "qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=plugins\nQmlImports=qml\n")
with zipfile.ZipFile(A.python) as z:
    z.extractall(OUT / "python")

# Whatever those need, and what that needs.
where = [A.qt / "bin", A.llvm / "x86_64-w64-mingw32/bin"]
todo, seen = [f for f in OUT.rglob("*") if f.suffix in (".dll", ".exe") and "python" not in f.parts], set()
while todo:
    out = subprocess.run([A.llvm / "bin/llvm-objdump", "-p", todo.pop()], capture_output=True, text=True).stdout
    for name in re.findall(r"DLL Name: (\S+)", out):
        if name.lower() in seen:
            continue
        seen.add(name.lower())
        for d in where:
            if (d / name).exists() and not (OUT / name).exists():
                copy(d / name, OUT / name)
                todo.append(OUT / name)
# Plugins of modules left out would be missing their libraries.
size = sum(f.stat().st_size for f in OUT.rglob("*") if f.is_file())
print(f"{OUT}: {sum(1 for f in OUT.rglob('*') if f.is_file())} files, {size / 1e6:.0f} MB")

# Compilers write the builder's own folders into programs, for their messages.
home = str(pathlib.Path.home()).encode()
for f in OUT.rglob("*.exe"):
    data = f.read_bytes()
    if home in data:
        f.write_bytes(data.replace(home, b"/" + b"-" * (len(home) - 1)))

# The zip install.cmd unpacks: app/…, the linked names left out.
if A.zip:
    with zipfile.ZipFile(A.zip, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in sorted(p for p in OUT.rglob("*") if p.is_file()):
            info = zipfile.ZipInfo("app/" + f.relative_to(OUT).as_posix(), (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, f.read_bytes(), compresslevel=9)
    print(f"{A.zip}: {A.zip.stat().st_size / 1e6:.0f} MB")
