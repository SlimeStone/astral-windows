"""One file per weight, out of the variable fonts in a folder (needs fonttools).

Windows' text engine is shy of the weights inside a variable font that isn't
installed for everyone, so bold would come out regular. static_fonts.py DIR
"""
import io
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

NAMES = {300: "Light", 400: "Regular", 500: "Medium", 600: "SemiBold", 700: "Bold", 800: "ExtraBold", 900: "Black"}
SKIP = {"MaterialSymbolsRounded.ttf"}  # icons: one weight, and its other axes are used


def name(font, family, weight, italic):
    style = (NAMES[weight] + (" Italic" if italic else "")).replace("Regular Italic", "Italic")
    basic = weight in (400, 700)
    ids = {1: family if basic else f"{family} {NAMES[weight]}", 2: style if basic else "Italic" if italic else "Regular", 3: f"{family} {style}; static",
           4: f"{family} {style}", 6: (family + "-" + style).replace(" ", ""), 16: family, 17: style}
    table = font["name"]
    table.names = [n for n in table.names if n.nameID not in (*ids, 21, 22, 25)]
    for i, text in ids.items():
        table.setName(text, i, 3, 1, 0x409)
        table.setName(text, i, 1, 0, 0)
    font["OS/2"].usWeightClass = weight
    fs = font["OS/2"].fsSelection & ~0b1100001 & ~(1 << 6)
    font["OS/2"].fsSelection = fs | (1 if italic else 0) | (1 << 5 if weight == 700 else 0) | (1 << 6 if weight == 400 and not italic else 0)
    font["head"].macStyle = (1 if weight == 700 else 0) | (2 if italic else 0)


def split(f):
    data = f.read_bytes()
    font = TTFont(io.BytesIO(data))
    if f.name in SKIP or "fvar" not in font:
        return
    axes = {a.axisTag: a for a in font["fvar"].axes}
    if "wght" not in axes:
        return
    names = font["name"]
    family = names.getDebugName(16) or names.getDebugName(1)
    italic = "Italic" in f.stem
    lo, hi = axes["wght"].minValue, axes["wght"].maxValue
    base = f.stem.split("[")[0].replace("-Regular", "").replace("-Italic", "")
    f.unlink()
    for w in NAMES:
        if not lo <= w <= hi:
            continue
        one = instancer.instantiateVariableFont(TTFont(io.BytesIO(data), recalcTimestamp=False), {"wght": w, **{t: a.defaultValue for t, a in axes.items() if t != "wght"}})
        if "STAT" in one:
            del one["STAT"]
        name(one, family, w, italic)
        one.save(f.with_name(f"{base}-{NAMES[w]}{'Italic' if italic else ''}.ttf"))


if __name__ == "__main__":
    with ProcessPoolExecutor(4) as pool:
        list(pool.map(split, sorted(Path(sys.argv[1]).glob("*.ttf"))))
