"""The Astral-Comet pointer for Windows: XCursor files -> .cur / .ani.

cursors.py SRC OUT WINDOWS_SCALE [ASTRAL_SCALE] [SIZE]
    prints the CursorBaseSize the files were drawn for

Linux draws the picture whose nominal size is nearest to SIZE x the desktop's
scale, pixel for pixel. Windows stretches a cursor to CursorBaseSize x its own
scale, so each picture is put, untouched, on a canvas of exactly that size.
"""
import struct
import sys
from pathlib import Path

NAMES = {  # Windows' roles <- the theme's pictures
    "Arrow": "left_ptr", "Help": "help", "AppStarting": "progress", "Wait": "wait", "Crosshair": "crosshair", "IBeam": "text",
    "NWPen": "crosshair", "No": "not-allowed", "SizeNS": "ns-resize", "SizeWE": "ew-resize", "SizeNWSE": "nwse-resize",
    "SizeNESW": "nesw-resize", "SizeAll": "move", "UpArrow": "left_ptr", "Hand": "pointer", "Pin": "pointer", "Person": "pointer",
}


def pictures(path, wanted):
    """The frames of the nominal size nearest to `wanted`: (w, h, hotx, hoty, ms, premultiplied BGRA)."""
    b = path.read_bytes()
    magic, _, _, count = struct.unpack_from("<4sIII", b)
    if magic != b"Xcur":
        raise ValueError(f"{path}: not an XCursor file")
    toc = [struct.unpack_from("<III", b, 16 + 12 * i) for i in range(count)]
    images = [(size, at) for kind, size, at in toc if kind == 0xFFFD0002]
    best = min({s for s, _ in images}, key=lambda s: (abs(s - wanted), s))
    out = []
    for size, at in images:
        if size == best:
            w, h, x, y, ms = struct.unpack_from("<IIIII", b, at + 16)
            out.append((w, h, x, y, ms, b[at + 36:at + 36 + w * h * 4]))
    return out


def cur(w, h, x, y, px, canvas):
    rows, mask = [], []
    for row in range(canvas - 1, -1, -1):  # bottom up
        line, bits = bytearray(canvas * 4), bytearray((canvas + 31) // 32 * 4)
        for col in range(canvas):
            a = 0
            if row < h and col < w:
                i = (row * w + col) * 4
                a = px[i + 3]
                if a:  # Windows wants the colours unmultiplied
                    line[col * 4:col * 4 + 4] = bytes(min(255, (c * 255 + a // 2) // a) for c in px[i:i + 3]) + bytes([a])
            if not a:
                bits[col // 8] |= 0x80 >> col % 8
        rows.append(line)
        mask.append(bits)
    body = struct.pack("<IiiHHIIiiII", 40, canvas, canvas * 2, 1, 32, 0, canvas * canvas * 4, 0, 0, 0, 0) + b"".join(rows) + b"".join(mask)
    side = canvas % 256
    return struct.pack("<HHH", 0, 2, 1) + struct.pack("<BBBBHHII", side, side, 0, 0, x, y, len(body), 22) + body


def chunk(name, data):
    return name + struct.pack("<I", len(data)) + data + b"\0" * (len(data) % 2)


def ani(frames, jiffies):
    head = struct.pack("<9I", 36, len(frames), len(frames), 0, 0, 32, 1, jiffies, 1)
    return chunk(b"RIFF", b"ACON" + chunk(b"anih", head) + chunk(b"LIST", b"fram" + b"".join(chunk(b"icon", f) for f in frames)))


def main():
    src, out, scale = Path(sys.argv[1]), Path(sys.argv[2]), float(sys.argv[3])
    ours = float(sys.argv[4]) if len(sys.argv) > 4 else 1.6
    size = float(sys.argv[5]) if len(sys.argv) > 5 else 24
    out.mkdir(parents=True, exist_ok=True)
    all_ = {n: pictures(src / n, size * ours) for n in set(NAMES.values())}
    widest = max(max(w, h) for frames in all_.values() for w, h, *_ in frames)
    base = 32  # Windows' sizes go in steps of 16
    while round(base * scale) < widest:
        base += 16
    canvas = round(base * scale)
    made = {}
    for n, frames in all_.items():
        files = [cur(w, h, x, y, px, canvas) for w, h, x, y, _, px in frames]
        made[n] = f"{n}.ani" if len(files) > 1 else f"{n}.cur"
        (out / made[n]).write_bytes(ani(files, max(1, round(frames[0][4] * 60 / 1000))) if len(files) > 1 else files[0])
    (out / "roles.txt").write_text("".join(f"{role}\t{made[n]}\n" for role, n in NAMES.items()), encoding="ascii", newline="\n")
    print(base)


main()
