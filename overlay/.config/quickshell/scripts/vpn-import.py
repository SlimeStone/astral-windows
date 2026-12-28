#!/usr/bin/env python3
"""Windows keeps WireGuard tunnels in WireGuard's own program: hand it over."""
import json, os, shutil, subprocess, sys

exe = shutil.which("wireguard.exe") or os.path.expandvars(r"%ProgramFiles%\WireGuard\wireguard.exe")
name = os.path.splitext(os.path.basename(sys.argv[1]))[0]
if not os.path.exists(exe):
    print(json.dumps({"ok": False, "uuid": "", "name": "", "error": "WireGuard isn't installed (winget install WireGuard.WireGuard)"}))
else:
    r = subprocess.run([exe, "/installtunnelservice", os.path.abspath(sys.argv[1])], capture_output=True, text=True)
    print(json.dumps({"ok": r.returncode == 0, "uuid": "", "name": name, "error": "" if r.returncode == 0 else "WireGuard needs administrator rights: import the file in its window"}))
