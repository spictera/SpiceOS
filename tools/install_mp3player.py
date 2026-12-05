#!/usr/bin/env python3
"""Install the native MP3Player application and an original generated sample."""
import argparse
from pathlib import Path
from install_workbench import install_entries
ROOT = Path(__file__).resolve().parent.parent


def package_entries(program):
    return [("MP3Player", program.read_bytes()), ("Music", None),
            ("Music/demo.mp3", (ROOT / "apps/mp3player/samples/demo.mp3").read_bytes())]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("disk")
    parser.add_argument("program", type=Path)
    args = parser.parse_args()
    install_entries(args.disk, package_entries(args.program))
    print("installed MP3Player and Music/demo.mp3")
