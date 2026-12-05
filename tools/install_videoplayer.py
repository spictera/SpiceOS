#!/usr/bin/env python3
"""Install the standalone MPEG player and an original generated test clip."""
import argparse
from pathlib import Path
from install_workbench import install_entries
ROOT = Path(__file__).resolve().parent.parent


def package_entries(program):
    return [("VideoPlayer", program.read_bytes()), ("Videos", None),
            ("Videos/demo.mpg", (ROOT / "apps/videoplayer/samples/demo.mpg").read_bytes())]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("disk")
    parser.add_argument("program", type=Path)
    args = parser.parse_args()
    install_entries(args.disk, package_entries(args.program))
    print("installed VideoPlayer and Videos/demo.mpg")
