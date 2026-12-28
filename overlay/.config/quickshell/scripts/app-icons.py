#!/usr/bin/env python3
"""app-icons.py NAME...: `name<TAB>path` for each icon the theme has.

Windows' version: the theme's links are in links.tsv, as symlinks need
rights here. Names it doesn't know (app:…) are the program's own icon, which
the shell asks the host for."""
import os
import sys

BASE = os.path.expanduser("~/.local/share/icons")


def load(theme):
    root, found = os.path.join(BASE, theme), {}
    for d, _, files in os.walk(root):
        for f in files:
            stem, ext = os.path.splitext(f)
            if ext in (".svg", ".png"):
                p = os.path.join(d, f).replace("\\", "/")
                if stem not in found or "/16/" in found[stem]:
                    found[stem] = p
    try:
        with open(os.path.join(root, "links.tsv"), encoding="utf-8") as f:
            for line in f:
                name, _, to = line.rstrip("\r\n").partition("\t")
                if to and (name not in found or "/16/" in found[name]):
                    found[name] = root.replace("\\", "/") + "/" + to
    except OSError:
        pass
    return found


sys.stdout.reconfigure(encoding="utf-8", newline="\n")
themes = [load(t) for t in ("Astral-Icons", "candy-icons")]
for name in sys.argv[1:]:
    if os.path.isabs(name) and os.path.exists(name):
        print(name, name, sep="\t")
        continue
    for t in themes:
        if name in t:
            print(name, "/" + t[name], sep="\t")
            break
