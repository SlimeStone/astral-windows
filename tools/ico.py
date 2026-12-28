#!/usr/bin/env python3
"""ico.py in.(svg|png) out.ico: an icon with every size Windows asks for."""
import struct, subprocess, sys

SIZES = (16, 20, 24, 32, 40, 48, 64, 96, 128, 256)


def render(src, size):
    p = subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), "-a", "--unlimited", src], capture_output=True)
    if p.returncode or not p.stdout:
        raise RuntimeError(p.stderr.decode(errors="replace").strip() or "nothing rendered")
    return p.stdout


def ico(images):
    """images: [(size, png bytes)]"""
    head = struct.pack("<HHH", 0, 1, len(images))
    at = 6 + 16 * len(images)
    body = b""
    for size, data in images:
        head += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(data), at + len(body))
        body += data
    return head + body


if __name__ == "__main__":
    with open(sys.argv[2], "wb") as f:
        f.write(ico([(s, render(sys.argv[1], s)) for s in SIZES]))
