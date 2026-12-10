#!/usr/bin/env python3
"""Concatenate native SPICEOS packages into one installer bundle blob.

The setup kernel embeds a single blob (installer/boot_payload.S). A bundle
holds several native packages so one USB stick can install the desktop and
the separate application packages in one pass.

Format (little endian):
    8 bytes  magic "SASBNDL\\0"
    u32      package count
    count * (u32 offset, u32 length)   offsets relative to the blob start
    packages appended back to back, each in native SASPKG1 format
"""

import argparse
import struct
from pathlib import Path
from tempfile import NamedTemporaryFile

MAGIC = b"SASBNDL\0"
PACKAGE_MAGIC = b"SASPKG1\0"


def make_bundle(outputs, inputs):
    if not 1 <= len(inputs) <= 255:
        raise ValueError("a bundle needs 1 to 255 packages")
    payloads = []
    for source in inputs:
        data = source.read_bytes()
        if data[:8] != PACKAGE_MAGIC:
            raise ValueError(f"{source} is not a native SASPKG1 package")
        payloads.append(data)
    header = struct.pack("<8sI", MAGIC, len(payloads))
    table = b""
    offset = len(header) + 8 * len(payloads)
    entries = []
    for data in payloads:
        entries.append(struct.pack("<II", offset, len(data)))
        offset += len(data)
    with NamedTemporaryFile(dir=outputs.parent, delete=False) as archive:
        temporary = Path(archive.name)
        archive.write(header)
        archive.write(b"".join(entries))
        for data in payloads:
            archive.write(data)
    temporary.replace(outputs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("packages", nargs="+", type=Path)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    try:
        make_bundle(args.output, args.packages)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"make_installer_bundle: {error}\n")


if __name__ == "__main__":
    main()
