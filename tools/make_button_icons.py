#!/usr/bin/env python3
"""Writes game/PortSystem/Buttons/Vita/<name>.bgra from the Vita button pictures in src/Port/Vita/Buttons.

Each file is named after the HUDTextures.Icons texture it stands in for, or the pad key it shows. It holds the width and height as two
little-endian 32-bit numbers, then the pixels as bytes in B, G, R, A order, rows from the top. The engine has no png
reader, so the pictures are decoded here. Usage: make_button_icons.py [output folder]
"""
import pathlib
import struct
import sys
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "src" / "Port" / "Vita" / "Buttons"
OUT = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "game" / "PortSystem" / "Buttons" / "Vita"

# the xbox icon, then the vita picture drawn instead. black, white and the stick clicks are on the rear touch pad.
ICONS = {
    "AButton": "cross",
    "BButton": "circle",
    "XButton": "square",
    "Ybutton": "triangle",
    "Blackbutton": "touchpad",
    "Whitebutton": "touchpad",
    "Dpad_mono": "dpad",
    "Dpad_blue": "dpad",
    # pad keys with no xbox icon, named after the key; the port makes a texture for each one found
    "GameLTrig": "leftbumper",
    "GameRTrig": "rightbumper",
    "GameDUp": "dpad-up",
    "GameDDown": "dpad-down",
    "GameDLeft": "dpad-left",
    "GameDRight": "dpad-right",
    "GameStart": "start",
    "GameBack": "select",
    "GameLStick": "touchpad",
    "GameRStick": "touchpad",
}


def read_png(path):
    """8-bit rgba or rgb png, not interlaced, as rows of rgba bytes."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path} is not a png")
    pos = 8
    idat = b""
    width = height = 0
    channels = 4
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or colour not in (2, 6) or interlace:
                raise ValueError(f"{path}: only 8-bit rgb or rgba, not interlaced")
            channels = 4 if colour == 6 else 3
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    raw = zlib.decompress(idat)
    stride = width * channels
    rows = []
    prev = bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind = raw[start]
        line = bytearray(raw[start + 1:start + 1 + stride])
        for i in range(stride):
            a = line[i - channels] if i >= channels else 0
            b = prev[i]
            c = prev[i - channels] if i >= channels else 0
            if kind == 1:
                line[i] = (line[i] + a) & 255
            elif kind == 2:
                line[i] = (line[i] + b) & 255
            elif kind == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line))
        prev = line
    if channels == 3:
        rows = [b"".join(row[i:i + 3] + b"\xff" for i in range(0, len(row), 3)) for row in rows]
    return width, height, rows


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for name, picture in ICONS.items():
        width, height, rows = read_png(SOURCE / f"{picture}.png")
        # the xbox icons are square, so a wide picture sits in the middle of a clear square instead of stretching
        size = max(width, height)
        left, top = (size - width) // 2, (size - height) // 2
        pixels = bytearray(struct.pack("<II", size, size))
        for y in range(size):
            row = rows[y - top] if top <= y < top + height else None
            for x in range(size):
                if row is None or not left <= x < left + width:
                    pixels += b"\0\0\0\0"
                    continue
                r, g, b, a = row[(x - left) * 4:(x - left) * 4 + 4]
                pixels += bytes((b, g, r, a))
        (OUT / f"{name}.bgra").write_bytes(pixels)
        print(f"wrote {OUT / name}.bgra from {picture}.png ({size}x{size})")


if __name__ == "__main__":
    main()
