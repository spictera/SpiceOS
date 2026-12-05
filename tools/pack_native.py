#!/usr/bin/env python3
"""Build a native SPICEOS package from the standard package staging tree."""

import argparse
import json
import struct
from pathlib import Path
from tempfile import NamedTemporaryFile, TemporaryDirectory
from zlib import crc32

from spice import DEFAULTS, checked_path, json_bytes, pack, package_metadata


def pack_native(stage, output):
    root = stage / "install" / "SYS:"
    manifest_path = stage / "manifest.json"
    if not root.is_dir() or root.is_symlink() or root.parent.is_symlink():
        raise ValueError(f"missing stage directory {root}")
    if output.resolve().is_relative_to(root.resolve()) or output.resolve() == manifest_path.resolve():
        raise ValueError("package output must be separate from its inputs")
    items = {}
    for source in root.rglob("*"):
        path = checked_path(source.relative_to(root).as_posix())
        if path.split("/")[0].lower().startswith((".spice-", ".saspkg-")):
            raise ValueError(f"reserved package receipt path: SYS:{path}")
        if source.is_symlink() or not (source.is_file() or source.is_dir()):
            raise ValueError(f"unsupported staged entry: {source}")
        items[path] = None if source.is_dir() else source
    if not 0 < len(items) <= 4096:
        raise ValueError("native packages require 1 to 4096 entries")
    manifest = json.loads(manifest_path.read_bytes())
    metadata = package_metadata(manifest, items)
    identity = f'{manifest["id"]} {manifest["version"]}'.encode("ascii")
    if len(identity) > 127 or any(not 32 <= byte <= 126 for byte in identity):
        raise ValueError("native package identity must be printable ASCII and at most 127 bytes")
    temporary = None
    try:
        with NamedTemporaryFile(dir=output.parent, delete=False) as archive:
            temporary = Path(archive.name)
            archive.write(struct.pack("<8sIH", b"SASPKG1\0", len(items), len(identity)))
            archive.write(identity)
            for path, source in sorted(items.items()):
                attrs = metadata[path]
                if (attrs["owner"], attrs["group"]) != (DEFAULTS["owner"], DEFAULTS["group"]):
                    raise ValueError(f"native format requires the installer account's owner/group: SYS:{path}")
                raw = path.encode("ascii")
                payload = b"" if source is None else source.read_bytes()
                archive.write(struct.pack("<HBBII", len(raw), source is None,
                                          attrs["permissions"], len(payload), crc32(payload)))
                archive.write(raw)
                archive.write(payload)
        temporary.replace(output)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def pack_entries(items, manifest, output, *, native=True):
    """Stage an existing installer file list and package it."""
    with TemporaryDirectory() as temporary:
        stage = Path(temporary)
        root = stage / "install" / "SYS:"
        root.mkdir(parents=True)
        for name, payload in items:
            destination = root / checked_path(name)
            if payload is None:
                destination.mkdir(parents=True, exist_ok=True)
            else:
                destination.parent.mkdir(parents=True, exist_ok=True)
                destination.write_bytes(payload)
        (stage / "manifest.json").write_bytes(json_bytes(manifest))
        (pack_native if native else pack)(stage, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        pack_native(args.stage, args.output)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"pack_native: {error}\n")


if __name__ == "__main__":
    main()
