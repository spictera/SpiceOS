#!/usr/bin/env python3
"""Build a standalone native SPICEOS application package."""
import argparse
from pathlib import Path

import install_espeak_data
import install_modplayer
import install_mp3player
import install_videoplayer
from pack_native import pack_entries

APP_ENTRIES = {
    "modplayer": install_modplayer.package_entries,
    "mp3player": install_mp3player.package_entries,
    "videoplayer": install_videoplayer.package_entries,
    "narrator": install_espeak_data.package_entries,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", choices=("scummvm", *APP_ENTRIES))
    parser.add_argument("program", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    if args.app == "scummvm":
        items = [("ScummVM", args.program.read_bytes())]
    else:
        items = APP_ENTRIES[args.app](args.program)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    pack_entries(items, {"format": 1, "id": args.app, "version": args.version}, args.output)
    print(f"Created {args.output}")


if __name__ == "__main__":
    main()
