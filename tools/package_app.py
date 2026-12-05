#!/usr/bin/env python3
"""Build a standalone native SPICEOS application package."""
import argparse
from pathlib import Path

import install_modplayer
import install_mp3player
from pack_native import pack_entries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", choices=("scummvm", "modplayer", "mp3player"))
    parser.add_argument("program", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    if args.app == "scummvm":
        items = [("ScummVM", args.program.read_bytes())]
    else:
        installer = install_modplayer if args.app == "modplayer" else install_mp3player
        items = installer.package_entries(args.program)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    pack_entries(items, {"format": 1, "id": args.app, "version": args.version}, args.output)
    print(f"Created {args.output}")


if __name__ == "__main__":
    main()
