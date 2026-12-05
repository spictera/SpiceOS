#!/usr/bin/env python3
"""Install the SVG .info files and their PNG images onto a SpiceFS disk."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from install_workbench import install_entries

ROOT = Path(__file__).resolve().parents[1] / "icons"
NAMES = (
    "def_drawer",
    "def_disk",
    "def_tool",
    "def_trash",
    "def_ram",
    "def_text",
    "def_picture",
)


def package_entries():
    items = [("ENVARC",None),("ENVARC/sys",None),("docs",None)]
    for name in NAMES:
        info = ROOT / "info" / f"{name}.info"
        png = ROOT / "png" / f"{name}.png"
        if not info.is_file() or not png.is_file():
            raise SystemExit("icon package is missing; run tools/make_icons.py")
        items.append((f"ENVARC/sys/{name}.info", info.read_bytes()))
        items.append((f"ENVARC/sys/{name}.png", png.read_bytes()))
    items.append(("docs/Pictures", None))
    items.append(("docs/Notes", (ROOT / "examples" / "Notes.txt").read_bytes()))
    items.append(("docs/Notes.info", (ROOT / "examples" / "Notes.info").read_bytes()))
    items.append(("docs/Pictures.info",
                  (ROOT / "examples" / "Pictures.info").read_bytes()))
    items.append(("docs/Photo.png", (ROOT / "png" / "def_picture.png").read_bytes()))
    # Classic native .info defaults supersede the older SVG metadata wrappers.
    for icon in sorted((ROOT / "native").iterdir()):
        if icon.suffix in (".icon",".info"):
            items.append((f"ENVARC/sys/{icon.name}",icon.read_bytes()))
    return items


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: install_icons.py <disk-image>")
    installed = install_entries(sys.argv[1], package_entries())
    print(f"installed {len(installed)} icon files")


if __name__ == "__main__":
    main()
