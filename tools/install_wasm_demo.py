#!/usr/bin/env python3
"""Install Signal Vault and prepare a WASI asset directory in a SASOSFS image."""
from pathlib import Path
import sys

from install_workbench import FLAG_USED, install_entries, load_directory


if __name__ == "__main__":
    disk, workbench, demo = map(Path, sys.argv[1:])
    _, _, _, _, files = load_directory(disk)
    existing = {entry["name"] for entry in files if entry["flags"] & FLAG_USED}
    directories = [(path, None) for path in ("apps", "apps/data") if path not in existing]
    install_entries(disk, [("Workbench", workbench.read_bytes()),
                           ("doom.wasm", demo.read_bytes()), *directories])
