#!/usr/bin/env python3
"""Install MODPlayer, the original demo tune and the supplied WOMAD sample."""
import argparse
from pathlib import Path
from install_workbench import install_entries
from generate_mod_fixture import module


def package_entries(program):
    sample = Path(__file__).resolve().parent.parent / "spiceos_modern.mod"
    return [("MODPlayer", program.read_bytes()), ("Music", None),
            ("Music/demo.mod", module()), ("Music/spiceos_modern.mod", sample.read_bytes())]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("disk")
    parser.add_argument("program", type=Path)
    args = parser.parse_args()
    install_entries(args.disk, package_entries(args.program))
    print("installed MODPlayer, Music/demo.mod and Music/spiceos_modern.mod")
