#!/usr/bin/env python3
"""Write the application icons and version to a Win32 resource file."""

import argparse
from pathlib import Path
import re
import struct

from PIL import Image


RT_ICON = 3
RT_GROUP_ICON = 14
RT_VERSION = 16
APP_ICON = 1


def record(resource_type, resource_id, contents):
    header = struct.pack("<IIHHHHIHHII", len(contents), 32,
                         0xFFFF, resource_type, 0xFFFF, resource_id,
                         0, 0x1030 if resource_type else 0,
                         0x0409 if resource_type else 0, 0, 0)
    return header + contents + bytes(-len(contents) % 4)


def icon_dib(path, size):
    with Image.open(path) as source:
        if source.size != (size, size):
            raise ValueError(f"{path} must be {size} by {size} pixels")
        pixels = list(source.convert("RGBA").getdata())

    if any(alpha not in (0, 255) for _, _, _, alpha in pixels):
        raise ValueError(f"{path} must have binary transparency")
    colours = sorted({(r, g, b) for r, g, b, a in pixels if a == 255} | {(0, 0, 0)})
    if len(colours) > 16:
        raise ValueError(f"{path} has too many colours for a 4-bit icon")
    palette = b"".join(bytes((b, g, r, 0)) for r, g, b in colours)
    palette += bytes(64 - len(palette))

    colour_stride = ((size * 4 + 31) // 32) * 4
    mask_stride = ((size + 31) // 32) * 4
    bitmap = bytearray(colour_stride * size)
    mask = bytearray(mask_stride * size)
    for y in range(size):
        source_row = (size - 1 - y) * size
        for x in range(size):
            r, g, b, alpha = pixels[source_row + x]
            if alpha:
                index = colours.index((r, g, b))
                bitmap[y * colour_stride + x // 2] |= index << (0 if x % 2 else 4)
            else:
                mask[y * mask_stride + x // 8] |= 0x80 >> (x % 8)

    header = struct.pack("<IiiHHIIiiII", 40, size, 2 * size, 1, 4, 0,
                         len(bitmap) + len(mask), 0, 0, 16, 0)
    return header + palette + bitmap + mask


def version_info():
    version = (Path(__file__).resolve().parents[1] / "version.h").read_text()
    match = re.search(r'^#define PELINKS_VERSION "(\d+)\.(\d+)\.(\d+)"$', version, re.M)
    if not match:
        raise ValueError("Invalid pElinks version")
    major, minor, patch = map(int, match.groups())
    high, low = (major << 16) | minor, patch << 16
    fixed = struct.pack("<13I", 0xFEEF04BD, 0x10000, high, low, high, low,
                        0x3F, 0, 4, 1, 0, 0, 0)
    key = "VS_VERSION_INFO\0".encode("utf-16le")
    padding = bytes(-(6 + len(key)) % 4)
    return struct.pack("<HHH", 6 + len(key) + len(padding) + len(fixed),
                       len(fixed), 0) + key + padding + fixed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("small", type=Path)
    parser.add_argument("large", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()

    try:
        resource = bytearray(record(0, 0, b""))
        group = bytearray(struct.pack("<HHH", 0, 1, 2))
        for icon_id, (path, size) in enumerate(((args.small, 16), (args.large, 32)), 1):
            bitmap = icon_dib(path, size)
            resource += record(RT_ICON, icon_id, bitmap)
            group += struct.pack("<BBBBHHIH", size, size, 16, 0, 1, 4, len(bitmap), icon_id)
        resource += record(RT_GROUP_ICON, APP_ICON, group)
        resource += record(RT_VERSION, 1, version_info())
        args.output.write_bytes(resource)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
