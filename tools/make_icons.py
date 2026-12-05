#!/usr/bin/env python3
"""Draw the Workbench icon package as SVG source and uncompressed PNG."""

import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "icons"
SIDE = 32

ICONS = {
    "def_drawer": [
        (2, 8, 14, 4, "c4923a"),
        (2, 11, 28, 16, "e2b84a"),
        (2, 11, 28, 4, "f6e2a0"),
        (4, 18, 24, 2, "a87428"),
    ],
    "def_disk": [
        (6, 4, 20, 24, "d5dbe3"),
        (6, 4, 20, 4, "f4f7fb"),
        (14, 6, 4, 2, "9aa3ad"),
        (8, 10, 16, 8, "1f4e9a"),
        (10, 21, 12, 2, "8b93a0"),
    ],
    "def_tool": [
        (6, 4, 20, 18, "f7f7f7"),
        (6, 4, 20, 5, "3d6ea5"),
        (9, 12, 14, 1, "8a8a8a"),
        (9, 15, 10, 1, "8a8a8a"),
        (8, 24, 16, 4, "c8cdd4"),
    ],
    "def_trash": [
        (12, 3, 8, 3, "666666"),
        (8, 6, 16, 3, "d5dde4"),
        (9, 10, 14, 16, "7d8b99"),
        (9, 10, 14, 3, "c5d0da"),
        (12, 14, 2, 8, "eef3f6"),
        (17, 14, 2, 8, "eef3f6"),
    ],
    "def_ram": [
        (8, 5, 2, 3, "c0c6d0"),
        (13, 5, 2, 3, "c0c6d0"),
        (18, 5, 2, 3, "c0c6d0"),
        (23, 5, 2, 3, "c0c6d0"),
        (8, 24, 2, 3, "c0c6d0"),
        (13, 24, 2, 3, "c0c6d0"),
        (18, 24, 2, 3, "c0c6d0"),
        (23, 24, 2, 3, "c0c6d0"),
        (6, 8, 20, 16, "1f4e9a"),
        (8, 11, 16, 6, "d8ecff"),
        (9, 19, 14, 2, "163a78"),
    ],
    "def_text": [
        (8, 3, 16, 24, "ffffff"),
        (18, 3, 6, 6, "d0d4da"),
        (8, 3, 16, 1, "c8cdd4"),
        (8, 26, 16, 1, "c8cdd4"),
        (8, 3, 1, 24, "c8cdd4"),
        (23, 8, 1, 19, "c8cdd4"),
        (11, 12, 8, 1, "1f4e9a"),
        (11, 16, 10, 1, "1f4e9a"),
        (11, 20, 7, 1, "1f4e9a"),
    ],
    "def_picture": [
        (4, 6, 24, 20, "5a6570"),
        (6, 8, 20, 16, "7eb6e6"),
        (6, 16, 20, 8, "6aaa5a"),
        (20, 10, 4, 4, "e6a100"),
    ],
}


def paint(rects):
    pixels = [[None] * SIDE for _ in range(SIDE)]
    for x, y, width, height, color in rects:
        for row in range(y, y + height):
            for column in range(x, x + width):
                if 0 <= column < SIDE and 0 <= row < SIDE:
                    pixels[row][column] = color
    return pixels


def svg_document(name, rects):
    body = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        '<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 32 32">',
        "<metadata>",
        '<ambient:icondata xmlns:ambient="http://www.morphos-team.net/morphos-icon-metadata/v1">',
        f'<image href="{name}.png"/>',
        "</ambient:icondata>",
        "</metadata>",
    ]
    for x, y, width, height, color in rects:
        body.append(
            f'<rect x="{x}" y="{y}" width="{width}" height="{height}" fill="#{color}"/>'
        )
    body.append("</svg>\n")
    return "\n".join(body)


def adler32(data):
    a = 1
    b = 0
    for byte in data:
        a = (a + byte) % 65521
        b = (b + a) % 65521
    return (b << 16) | a


def stored_zlib(data):
    length = len(data)
    block = bytes([0x01]) + struct.pack("<HH", length, length ^ 0xFFFF) + data
    return bytes([0x78, 0x01]) + block + struct.pack(">I", adler32(data))


def chunk(tag, data):
    return (struct.pack(">I", len(data)) + tag + data +
            struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))


def png_bytes(pixels):
    raw = bytearray()
    for row in pixels:
        raw.append(0)
        for color in row:
            if color is None:
                raw.extend(b"\0\0\0\0")
            else:
                raw.extend(bytes.fromhex(color))
                raw.append(255)
    ihdr = struct.pack(">IIBBBBB", SIDE, SIDE, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", stored_zlib(raw))
    png += chunk(b"IEND", b"")
    zlib.decompress(stored_zlib(raw))
    return png


def linked_info(href):
    return (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 32 32">\n'
        "<metadata>\n"
        '<ambient:icondata xmlns:ambient="http://www.morphos-team.net/morphos-icon-metadata/v1">\n'
        f'<image href="{href}"/>\n'
        "</ambient:icondata>\n"
        "</metadata>\n"
        "</svg>\n"
    )


def main():
    for folder in ("svg", "png", "info", "examples"):
        (ROOT / folder).mkdir(parents=True, exist_ok=True)
    for name, rects in ICONS.items():
        document = svg_document(name, rects)
        (ROOT / "svg" / f"{name}.svg").write_text(document)
        (ROOT / "info" / f"{name}.info").write_text(document)
        (ROOT / "png" / f"{name}.png").write_bytes(png_bytes(paint(rects)))
    (ROOT / "examples" / "Notes.txt").write_text("Notes\n")
    (ROOT / "examples" / "Notes.info").write_text(linked_info("def_text.png"))
    (ROOT / "examples" / "Pictures.info").write_text(linked_info("def_drawer.png"))
    print(f"wrote {len(ICONS)} icons into {ROOT}")


if __name__ == "__main__":
    main()
