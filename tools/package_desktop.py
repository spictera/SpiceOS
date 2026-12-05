#!/usr/bin/env python3
"""Package the standard desktop files at the destinations used by the build."""
import argparse
from pathlib import Path

import install_espeak_data
import install_icons
import install_videoplayer
from pack_native import pack_entries

ROOT = Path(__file__).resolve().parent.parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--version", required=True)
    parser.add_argument("--native", action="store_true")
    args = parser.parse_args()
    items = [
        ("SYS/Prefs", None), ("Workbench", (ROOT / "workbench.bin").read_bytes()),
        *install_videoplayer.package_entries(ROOT / "videoplayer.bin"),
        *install_icons.package_entries(),
        *install_espeak_data.package_entries(ROOT / "narrator.bin"),
    ]
    if args.native:
        items.append(("Boot/kernel.elf", (ROOT / "kernel.elf").read_bytes()))
    manifest = {"format": 1, "id": "spiceos-desktop", "version": args.version}
    if args.native:
        manifest["entries"] = {
            "SYS:Boot": {"permissions": 1},
            "SYS:Boot/kernel.elf": {"permissions": 1},
        }
    pack_entries(items, manifest, args.output, native=args.native)
    print(f"Created {args.output}")


if __name__ == "__main__":
    main()
